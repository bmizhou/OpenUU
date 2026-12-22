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
/// - Custom / game cursor bitmap extraction via GetIconInfo + GetDIBits preserving original
///   resolution &amp; exact hotspot (proportional cap only above 128px), with FNV-1a hash caching:
///   first encounter emits "CUR_IMG:&lt;hash&gt;:&lt;hotX&gt;,&lt;hotY&gt;:&lt;base64Png&gt;", subsequent repeats emit
///   8-byte "CUR_HASH:&lt;hash&gt;" for instant 0ms client switching.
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
    /// Thread-safe request to reset cursor dedup &amp; PNG hash cache when a new remote client connects.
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
                    emit($"CUR:{sysId}");
                }
                return;
            }

            // 2. Custom / application / game cursor
            _lastSystemCurId = 0;
            ExtractAndEmitCustomCursor(ci.hCursor, emit);
        }
        catch
        {
        }
    }

    private void ExtractAndEmitCustomCursor(IntPtr hCursor, Action<string> emit)
    {
        if (!Win32Interop.GetIconInfo(hCursor, out var iinfo))
            return;

        try
        {
            int hotX = iinfo.xHotspot;
            int hotY = iinfo.yHotspot;
            bool isColor = iinfo.hbmColor != IntPtr.Zero;
            IntPtr refBmp = isColor ? iinfo.hbmColor : iinfo.hbmMask;
            if (refBmp == IntPtr.Zero)
                return;

            if (Win32Interop.GetObjectBitmap(refBmp, Marshal.SizeOf<Win32Interop.BITMAP>(), out var bm) == 0)
                return;

            int width = bm.bmWidth;
            int height = isColor ? bm.bmHeight : bm.bmHeight / 2;
            if (width <= 0 || height <= 0 || width > 512 || height > 512)
                return;

            byte[] bgra = new byte[width * height * 4];
            if (!ReadCursorBgraPixels(iinfo, isColor, width, height, bgra))
                return;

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

            uint hash = ComputeCursorHash(finalW, finalH, hotX, hotY, bgra);
            if (hash == _lastSentCursorHash)
                return;
            _lastSentCursorHash = hash;

            if (_sentCursorHashes.Contains(hash))
            {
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
            emit($"CUR_IMG:{hash}:{hotX},{hotY}:{b64}");
        }
        finally
        {
            if (iinfo.hbmColor != IntPtr.Zero)
                Win32Interop.DeleteObject(iinfo.hbmColor);
            if (iinfo.hbmMask != IntPtr.Zero)
                Win32Interop.DeleteObject(iinfo.hbmMask);
        }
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

                bool hasAlpha = false;
                for (int i = 3; i < bgra.Length; i += 4)
                {
                    if (bgra[i] != 0)
                    {
                        hasAlpha = true;
                        break;
                    }
                }

                if (!hasAlpha && iinfo.hbmMask != IntPtr.Zero)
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
                return true;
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
                        // Opaque black
                        bgra[i] = 0;
                        bgra[i + 1] = 0;
                        bgra[i + 2] = 0;
                        bgra[i + 3] = 255;
                        anyOpaque = true;
                    }
                    else if (!andBit && xorBit)
                    {
                        // Opaque white
                        bgra[i] = 255;
                        bgra[i + 1] = 255;
                        bgra[i + 2] = 255;
                        bgra[i + 3] = 255;
                        anyOpaque = true;
                    }
                    else if (andBit && xorBit)
                    {
                        // Invert (XOR) pixel -> render as opaque white so monochrome XOR cursors remain visible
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
