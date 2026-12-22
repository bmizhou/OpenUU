using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using OpenUU.Shared;

namespace OpenUU.Host;

/// <summary>
/// WorkMate-style high-precision Host cursor tracker.
/// - Zero-overhead standard system cursor detection (14 Win32 IDC_* handles -> "CUR:&lt;id&gt;").
/// - Hidden cursor tracking ("CUR:0") with hash reset so restored cursors are never dropped.
/// - Custom / game cursor bitmap extraction via DrawIconEx (primary, matching Qt QImage::fromHICON)
///   with GetDIBits color+mask / monochrome AND+XOR fallback, preserving original resolution &amp; exact
///   hotspot (proportional cap only above 128px), with FNV-1a hash caching:
///   first encounter emits "CUR_IMG:&lt;hash&gt;:&lt;hotX&gt;,&lt;hotY&gt;:&lt;base64Png&gt;", subsequent repeats emit
///   "CUR_HASH:&lt;hash&gt;" for instant 0ms client switching.
/// </summary>
internal sealed class HostCursorTracker
{
    private const int MaxCursorDimension = 128;
    private const int MaxCachedHashes = 256;
    private static readonly IntPtr HiddenCursorSentinel = new(1);

    private static readonly Lazy<Dictionary<IntPtr, uint>> SystemCursorIds = new(BuildSystemCursorIdMap);

    private readonly HashSet<uint> _sentCursorHashes = new();
    private IntPtr _lastHCursor = IntPtr.Zero;
    private uint _lastSystemCurId;
    private uint _lastSentCursorHash;
    private volatile bool _resetPending;

    /// <summary>
    /// Thread-safe request to reset cursor dedup &amp; PNG hash cache when a new remote client connects
    /// or starts a new stream session.
    /// </summary>
    public void RequestReset()
    {
        _resetPending = true;
    }

    /// <summary>
    /// Inspects the current active desktop cursor on the caller's thread (must already be synced
    /// to the active input desktop when running as SYSTEM service) and emits a cursor update payload
    /// if the cursor visibility, system ID, or custom image hash changed.
    /// </summary>
    public void PollAndEmit(Action<string>? emit)
    {
        if (emit == null) return;

        if (_resetPending)
        {
            _resetPending = false;
            _lastHCursor = IntPtr.Zero;
            _lastSystemCurId = 0;
            _lastSentCursorHash = 0;
            _sentCursorHashes.Clear();
        }

        try
        {
            var ci = new Win32Interop.CURSORINFO { cbSize = Marshal.SizeOf<Win32Interop.CURSORINFO>() };
            if (!Win32Interop.GetCursorInfo(ref ci))
                return;

            if ((ci.flags & Win32Interop.CURSOR_SHOWING) == 0 || ci.hCursor == IntPtr.Zero)
            {
                if (_lastHCursor != HiddenCursorSentinel)
                {
                    _lastHCursor = HiddenCursorSentinel;
                    _lastSystemCurId = 0;
                    _lastSentCursorHash = 0;
                    OpenUULogger.Shared.Debug("CURSOR", "Host emit CUR:0 (hidden)");
                    emit("CUR:0");
                }
                return;
            }

            if (ci.hCursor == _lastHCursor)
                return;

            _lastHCursor = ci.hCursor;

            // 1. Standard system cursor (fast path, zero GDI allocation)
            if (SystemCursorIds.Value.TryGetValue(ci.hCursor, out uint sysId))
            {
                if (sysId != _lastSystemCurId)
                {
                    _lastSentCursorHash = 0;
                    _lastSystemCurId = sysId;
                    OpenUULogger.Shared.Debug("CURSOR", $"Host emit CUR:{sysId}");
                    emit($"CUR:{sysId}");
                }
                return;
            }

            // 2. Custom / application / game cursor
            _lastSystemCurId = 0;
            ExtractAndEmitCustomCursor(ci.hCursor, emit);
        }
        catch (Exception ex)
        {
            OpenUULogger.Shared.Warn("CURSOR", $"Host cursor poll failed: {ex.Message}");
        }
    }

    /// <summary>
    /// Extracts a custom HCURSOR into a WorkMate-compatible "CUR_IMG:..." payload (used both at runtime
    /// and in verification tests).
    /// </summary>
    internal bool TryExtractCustomCursorBgra(IntPtr hCursor, out byte[] bgra, out int width, out int height, out int hotX, out int hotY)
    {
        bgra = Array.Empty<byte>();
        width = 0;
        height = 0;
        hotX = 0;
        hotY = 0;

        if (!Win32Interop.GetIconInfo(hCursor, out var iinfo))
            return false;

        try
        {
            hotX = iinfo.xHotspot;
            hotY = iinfo.yHotspot;
            bool isColor = iinfo.hbmColor != IntPtr.Zero;
            IntPtr refBmp = isColor ? iinfo.hbmColor : iinfo.hbmMask;
            if (refBmp == IntPtr.Zero)
                return false;

            if (Win32Interop.GetObjectBitmap(refBmp, Marshal.SizeOf<Win32Interop.BITMAP>(), out var bm) == 0)
                return false;

            width = bm.bmWidth;
            height = isColor ? bm.bmHeight : bm.bmHeight / 2;
            if (width <= 0 || height <= 0 || width > 512 || height > 512)
                return false;

            bgra = new byte[width * height * 4];

            // Primary path (matching WorkMate QImage::fromHICON): DrawIconEx onto a zeroed 32-bit DIBSection.
            // Handles 32-bit ARGB, premultiplied alpha, indexed/DDB, and animated (.ani) cursors cleanly.
            if (TryDrawCursorWithDrawIconEx(hCursor, width, height, bgra))
                return true;

            // Fallback path: direct GetDIBits from hbmColor + hbmMask or monochrome AND/XOR mask.
            return ReadCursorBgraPixels(iinfo, isColor, width, height, bgra);
        }
        finally
        {
            if (iinfo.hbmColor != IntPtr.Zero)
                Win32Interop.DeleteObject(iinfo.hbmColor);
            if (iinfo.hbmMask != IntPtr.Zero)
                Win32Interop.DeleteObject(iinfo.hbmMask);
        }
    }

    private void ExtractAndEmitCustomCursor(IntPtr hCursor, Action<string> emit)
    {
        if (!TryExtractCustomCursorBgra(hCursor, out byte[] bgra, out int width, out int height, out int hotX, out int hotY))
        {
            OpenUULogger.Shared.Debug("CURSOR", $"Host failed to extract custom hCursor=0x{hCursor.ToInt64():X}");
            return;
        }

        int finalW = width;
        int finalH = height;
        BitmapSource bmp = BitmapSource.Create(
            width,
            height,
            96.0,
            96.0,
            PixelFormats.Bgra32,
            null,
            bgra,
            width * 4
        );

        // Preserve original resolution & exact hotspot; only downscale extreme >128px cursors proportionally
        if (width > MaxCursorDimension || height > MaxCursorDimension)
        {
            double scale = Math.Min(MaxCursorDimension / (double)width, MaxCursorDimension / (double)height);
            var scaled = new TransformedBitmap(bmp, new ScaleTransform(scale, scale));
            scaled.Freeze();
            finalW = Math.Max(1, scaled.PixelWidth);
            finalH = Math.Max(1, scaled.PixelHeight);
            hotX = Math.Clamp((int)Math.Round(hotX * (finalW / (double)width)), 0, finalW - 1);
            hotY = Math.Clamp((int)Math.Round(hotY * (finalH / (double)height)), 0, finalH - 1);

            var converted = new FormatConvertedBitmap(scaled, PixelFormats.Bgra32, null, 0);
            converted.Freeze();
            bgra = new byte[finalW * finalH * 4];
            converted.CopyPixels(bgra, finalW * 4, 0);
            bmp = converted;
        }
        else
        {
            bmp.Freeze();
            hotX = Math.Clamp(hotX, 0, finalW - 1);
            hotY = Math.Clamp(hotY, 0, finalH - 1);
        }

        if (!HasAnyOpaquePixel(bgra))
            return;

        uint hash = ComputeCursorHash(finalW, finalH, hotX, hotY, bgra);
        if (hash == _lastSentCursorHash)
            return;
        _lastSentCursorHash = hash;

        if (_sentCursorHashes.Contains(hash))
        {
            OpenUULogger.Shared.Debug("CURSOR", $"Host emit CUR_HASH:{hash}");
            emit($"CUR_HASH:{hash}");
            return;
        }

        if (_sentCursorHashes.Count >= MaxCachedHashes)
            _sentCursorHashes.Clear();
        _sentCursorHashes.Add(hash);

        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(bmp));
        using var ms = new MemoryStream(1024);
        encoder.Save(ms);
        string b64 = Convert.ToBase64String(ms.GetBuffer(), 0, (int)ms.Length);
        OpenUULogger.Shared.Debug("CURSOR", $"Host emit CUR_IMG hash={hash} {finalW}x{finalH} hot=({hotX},{hotY}) png={ms.Length}B");
        emit($"CUR_IMG:{hash}:{hotX},{hotY}:{b64}");
    }

    private static bool TryDrawCursorWithDrawIconEx(IntPtr hCursor, int width, int height, byte[] outBgra)
    {
        IntPtr screenDc = Win32Interop.GetDC(IntPtr.Zero);
        if (screenDc == IntPtr.Zero)
            return false;

        IntPtr memDc = Win32Interop.CreateCompatibleDC(screenDc);
        if (memDc == IntPtr.Zero)
        {
            Win32Interop.ReleaseDC(IntPtr.Zero, screenDc);
            return false;
        }

        IntPtr hDib = IntPtr.Zero;
        IntPtr prevObj = IntPtr.Zero;
        try
        {
            var bmi = new Win32Interop.BITMAPINFO
            {
                bmiHeader = new Win32Interop.BITMAPINFOHEADER
                {
                    biSize = (uint)Marshal.SizeOf<Win32Interop.BITMAPINFOHEADER>(),
                    biWidth = width,
                    biHeight = -height, // top-down
                    biPlanes = 1,
                    biBitCount = 32,
                    biCompression = Win32Interop.BI_RGB
                }
            };

            hDib = Win32Interop.CreateDIBSection(memDc, ref bmi, Win32Interop.DIB_RGB_COLORS, out IntPtr pBits, IntPtr.Zero, 0);
            if (hDib == IntPtr.Zero || pBits == IntPtr.Zero)
                return false;

            // Zero-initialize so any untouched pixel remains transparent (0x00000000)
            Array.Clear(outBgra, 0, outBgra.Length);
            Marshal.Copy(outBgra, 0, pBits, outBgra.Length);

            prevObj = Win32Interop.SelectObject(memDc, hDib);
            if (!Win32Interop.DrawIconEx(memDc, 0, 0, hCursor, width, height, 0, IntPtr.Zero, Win32Interop.DI_NORMAL))
                return false;

            Marshal.Copy(pBits, outBgra, 0, outBgra.Length);
            // If the cursor has an alpha channel, DrawIconEx preserves alpha != 0.
            // Legacy 24-bit color+mask / monochrome cursors leave alpha == 0 -> fall back to mask-aware GetDIBits.
            return HasAnyOpaquePixel(outBgra);
        }
        finally
        {
            if (prevObj != IntPtr.Zero) Win32Interop.SelectObject(memDc, prevObj);
            if (hDib != IntPtr.Zero) Win32Interop.DeleteObject(hDib);
            Win32Interop.DeleteDC(memDc);
            Win32Interop.ReleaseDC(IntPtr.Zero, screenDc);
        }
    }

    private static bool HasAnyOpaquePixel(byte[] bgra)
    {
        for (int i = 3; i < bgra.Length; i += 4)
        {
            if (bgra[i] != 0)
                return true;
        }
        return false;
    }

    private static bool ReadCursorBgraPixels(
        in Win32Interop.ICONINFO iinfo,
        bool isColor,
        int width,
        int height,
        byte[] bgra)
    {
        IntPtr screenDc = Win32Interop.GetDC(IntPtr.Zero);
        if (screenDc == IntPtr.Zero)
            return false;

        IntPtr memDc = Win32Interop.CreateCompatibleDC(screenDc);
        if (memDc == IntPtr.Zero)
        {
            Win32Interop.ReleaseDC(IntPtr.Zero, screenDc);
            return false;
        }

        try
        {
            var bmi = new Win32Interop.BITMAPINFO
            {
                bmiHeader = new Win32Interop.BITMAPINFOHEADER
                {
                    biSize = (uint)Marshal.SizeOf<Win32Interop.BITMAPINFOHEADER>(),
                    biWidth = width,
                    biHeight = -height, // top-down DIB
                    biPlanes = 1,
                    biBitCount = 32,
                    biCompression = Win32Interop.BI_RGB
                }
            };

            if (isColor)
            {
                if (Win32Interop.GetDIBits(memDc, iinfo.hbmColor, 0, (uint)height, bgra, ref bmi, Win32Interop.DIB_RGB_COLORS) == 0)
                    return false;

                if (!HasAnyOpaquePixel(bgra) && iinfo.hbmMask != IntPtr.Zero)
                {
                    byte[] mask = new byte[width * height * 4];
                    if (Win32Interop.GetDIBits(memDc, iinfo.hbmMask, 0, (uint)height, mask, ref bmi, Win32Interop.DIB_RGB_COLORS) != 0)
                    {
                        for (int i = 0; i < bgra.Length; i += 4)
                        {
                            bool maskTransparent = (mask[i] | mask[i + 1] | mask[i + 2]) != 0;
                            if (!maskTransparent)
                            {
                                bgra[i + 3] = 255;
                            }
                            else
                            {
                                bgra[i] = 0;
                                bgra[i + 1] = 0;
                                bgra[i + 2] = 0;
                                bgra[i + 3] = 0;
                            }
                        }
                    }
                }
                return HasAnyOpaquePixel(bgra);
            }
            else
            {
                if (iinfo.hbmMask == IntPtr.Zero)
                    return false;

                int doubleH = height * 2;
                bmi.bmiHeader.biHeight = -doubleH;
                byte[] mask = new byte[width * doubleH * 4];
                if (Win32Interop.GetDIBits(memDc, iinfo.hbmMask, 0, (uint)doubleH, mask, ref bmi, Win32Interop.DIB_RGB_COLORS) == 0)
                    return false;

                int planeBytes = width * height * 4;
                bool anyOpaque = false;
                for (int i = 0; i < planeBytes; i += 4)
                {
                    bool andBit = (mask[i] | mask[i + 1] | mask[i + 2]) != 0;
                    bool xorBit = (mask[planeBytes + i] | mask[planeBytes + i + 1] | mask[planeBytes + i + 2]) != 0;
                    if (!andBit && !xorBit)
                    {
                        bgra[i] = 0;
                        bgra[i + 1] = 0;
                        bgra[i + 2] = 0;
                        bgra[i + 3] = 255;
                        anyOpaque = true;
                    }
                    else if ((!andBit && xorBit) || (andBit && xorBit))
                    {
                        bgra[i] = 255;
                        bgra[i + 1] = 255;
                        bgra[i + 2] = 255;
                        bgra[i + 3] = 255;
                        anyOpaque = true;
                    }
                    else
                    {
                        bgra[i] = 0;
                        bgra[i + 1] = 0;
                        bgra[i + 2] = 0;
                        bgra[i + 3] = 0;
                    }
                }
                return anyOpaque;
            }
        }
        finally
        {
            Win32Interop.DeleteDC(memDc);
            Win32Interop.ReleaseDC(IntPtr.Zero, screenDc);
        }
    }

    private static uint ComputeCursorHash(int width, int height, int hotX, int hotY, byte[] bgra)
    {
        uint hash = 2166136261u;
        static void Mix(ref uint h, uint v)
        {
            h ^= v;
            h *= 16777619u;
        }

        Mix(ref hash, (uint)width);
        Mix(ref hash, (uint)height);
        Mix(ref hash, (uint)hotX);
        Mix(ref hash, (uint)hotY);

        var pixels = MemoryMarshal.Cast<byte, uint>(bgra.AsSpan());
        for (int i = 0; i < pixels.Length; i++)
            Mix(ref hash, pixels[i]);

        hash &= 0x7FFFFFFFu;
        return hash == 0 ? 1u : hash;
    }

    private static Dictionary<IntPtr, uint> BuildSystemCursorIdMap()
    {
        var map = new Dictionary<IntPtr, uint>(16);
        void Add(int id)
        {
            IntPtr h = Win32Interop.LoadCursor(IntPtr.Zero, id);
            if (h != IntPtr.Zero)
                map[h] = (uint)id;
        }

        Add(Win32Interop.IDC_ARROW);
        Add(Win32Interop.IDC_IBEAM);
        Add(Win32Interop.IDC_WAIT);
        Add(Win32Interop.IDC_CROSS);
        Add(Win32Interop.IDC_UPARROW);
        Add(Win32Interop.IDC_SIZENWSE);
        Add(Win32Interop.IDC_SIZENESW);
        Add(Win32Interop.IDC_SIZEWE);
        Add(Win32Interop.IDC_SIZENS);
        Add(Win32Interop.IDC_SIZEALL);
        Add(Win32Interop.IDC_NO);
        Add(Win32Interop.IDC_HAND);
        Add(Win32Interop.IDC_APPSTARTING);
        Add(Win32Interop.IDC_HELP);
        return map;
    }
}
