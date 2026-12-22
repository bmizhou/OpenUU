using System.IO;
using System.Runtime.InteropServices;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32.SafeHandles;
using OpenUU.Shared;

namespace OpenUU.Client;

/// <summary>
/// WorkMate-style Client cursor manager for WPF ProxyWindow.
/// Supports:
/// - "CUR:&lt;win32Id&gt;" (all 14 standard system cursors + CUR:0 hidden rule keeping custom cursor)
/// - "CUR_IMG:&lt;hash&gt;:&lt;hotX&gt;,&lt;hotY&gt;:&lt;base64Png&gt;" -> native Win32 32-bit ARGB HCURSOR with exact hotspot
/// - "CUR_HASH:&lt;hash&gt;" -> 0ms cached custom cursor lookup
/// - Legacy OpenUU cursor names ("arrow", "ibeam", "pointing_hand", etc.) from macOS/Linux hosts
/// </summary>
internal sealed class RemoteCursorManager : IDisposable
{
    private const int MaxCachedCursors = 256;

    private readonly Dictionary<uint, System.Windows.Input.Cursor> _customCache = new();
    private readonly List<uint> _cacheOrder = new();
    private System.Windows.Input.Cursor? _lastCustomCursor;
    private bool _hasCustomCursor;
    private uint _lastSystemCursorId;
    private bool _disposed;

    public System.Windows.Input.Cursor CurrentCursor { get; private set; } = System.Windows.Input.Cursors.Arrow;

    public System.Windows.Input.Cursor Apply(string? payload)
    {
        if (_disposed || string.IsNullOrEmpty(payload))
            return CurrentCursor;

        if (payload.StartsWith("CUR:", StringComparison.Ordinal))
        {
            if (uint.TryParse(payload.AsSpan(4), out uint curId))
                return ApplySystemCursorId(curId);
            return CurrentCursor;
        }

        if (payload.StartsWith("CUR_HASH:", StringComparison.Ordinal))
        {
            if (uint.TryParse(payload.AsSpan(9), out uint hash) &&
                _customCache.TryGetValue(hash, out var cached))
            {
                _lastCustomCursor = cached;
                _hasCustomCursor = true;
                _lastSystemCursorId = 0;
                CurrentCursor = cached;
                return CurrentCursor;
            }

            _hasCustomCursor = false;
            CurrentCursor = System.Windows.Input.Cursors.Arrow;
            return CurrentCursor;
        }

        if (payload.StartsWith("CUR_IMG:", StringComparison.Ordinal))
        {
            return ApplyCustomCursorImage(payload);
        }

        // Legacy OpenUU string protocol (macOS / Linux hosts)
        _hasCustomCursor = false;
        _lastSystemCursorId = 0;
        CurrentCursor = payload switch
        {
            "ibeam" => System.Windows.Input.Cursors.IBeam,
            "pointing_hand" => System.Windows.Input.Cursors.Hand,
            "resize_lr" or "resize_left" or "resize_right" => System.Windows.Input.Cursors.SizeWE,
            "resize_ud" or "resize_up" or "resize_down" => System.Windows.Input.Cursors.SizeNS,
            "resize_nwse" => System.Windows.Input.Cursors.SizeNWSE,
            "resize_nesw" => System.Windows.Input.Cursors.SizeNESW,
            "open_hand" or "closed_hand" => System.Windows.Input.Cursors.SizeAll,
            "crosshair" => System.Windows.Input.Cursors.Cross,
            "wait" => System.Windows.Input.Cursors.Wait,
            "appstarting" => System.Windows.Input.Cursors.AppStarting,
            "no" => System.Windows.Input.Cursors.No,
            "uparrow" => System.Windows.Input.Cursors.UpArrow,
            "help" => System.Windows.Input.Cursors.Help,
            _ => System.Windows.Input.Cursors.Arrow
        };
        return CurrentCursor;
    }

    private System.Windows.Input.Cursor ApplySystemCursorId(uint curId)
    {
        _lastSystemCursorId = curId;
        if (curId == 0)
        {
            // Match WorkMate office/game mode: when remote temporarily hides the cursor (e.g., casting/animation),
            // preserve the active custom cursor instead of flashing a jarring white Windows arrow.
            if (_hasCustomCursor && _lastCustomCursor != null)
            {
                CurrentCursor = _lastCustomCursor;
                return CurrentCursor;
            }
            CurrentCursor = System.Windows.Input.Cursors.Arrow;
            return CurrentCursor;
        }

        _hasCustomCursor = false;
        CurrentCursor = curId switch
        {
            Win32Interop.IDC_ARROW => System.Windows.Input.Cursors.Arrow,
            Win32Interop.IDC_IBEAM => System.Windows.Input.Cursors.IBeam,
            Win32Interop.IDC_WAIT => System.Windows.Input.Cursors.Wait,
            Win32Interop.IDC_CROSS => System.Windows.Input.Cursors.Cross,
            Win32Interop.IDC_UPARROW => System.Windows.Input.Cursors.UpArrow,
            Win32Interop.IDC_SIZENWSE => System.Windows.Input.Cursors.SizeNWSE,
            Win32Interop.IDC_SIZENESW => System.Windows.Input.Cursors.SizeNESW,
            Win32Interop.IDC_SIZEWE => System.Windows.Input.Cursors.SizeWE,
            Win32Interop.IDC_SIZENS => System.Windows.Input.Cursors.SizeNS,
            Win32Interop.IDC_SIZEALL => System.Windows.Input.Cursors.SizeAll,
            Win32Interop.IDC_NO => System.Windows.Input.Cursors.No,
            Win32Interop.IDC_HAND => System.Windows.Input.Cursors.Hand,
            Win32Interop.IDC_APPSTARTING => System.Windows.Input.Cursors.AppStarting,
            Win32Interop.IDC_HELP => System.Windows.Input.Cursors.Help,
            _ => System.Windows.Input.Cursors.Arrow
        };
        return CurrentCursor;
    }

    private System.Windows.Input.Cursor ApplyCustomCursorImage(string payload)
    {
        // Format: CUR_IMG:<hash>:<hotX>,<hotY>:<base64>
        const int prefixLen = 8;
        int c2 = payload.IndexOf(':', prefixLen);
        if (c2 < 0) return CurrentCursor;
        int c3 = payload.IndexOf(':', c2 + 1);
        if (c3 < 0) return CurrentCursor;

        uint.TryParse(payload.AsSpan(prefixLen, c2 - prefixLen), out uint hash);
        string hotPart = payload.Substring(c2 + 1, c3 - c2 - 1);
        string b64 = payload.Substring(c3 + 1);

        int hotX = 0;
        int hotY = 0;
        int comma = hotPart.IndexOf(',');
        if (comma >= 0)
        {
            int.TryParse(hotPart.AsSpan(0, comma), out hotX);
            int.TryParse(hotPart.AsSpan(comma + 1), out hotY);
        }

        if (hash != 0 && _customCache.TryGetValue(hash, out var existing))
        {
            _lastCustomCursor = existing;
            _hasCustomCursor = true;
            _lastSystemCursorId = 0;
            CurrentCursor = existing;
            return CurrentCursor;
        }

        try
        {
            byte[] pngBytes = Convert.FromBase64String(b64);
            using var ms = new MemoryStream(pngBytes, writable: false);
            var decoder = new PngBitmapDecoder(ms, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
            if (decoder.Frames.Count == 0)
                return CurrentCursor;

            BitmapSource frame = decoder.Frames[0];
            if (frame.Format != PixelFormats.Bgra32)
                frame = new FormatConvertedBitmap(frame, PixelFormats.Bgra32, null, 0);

            int w = frame.PixelWidth;
            int h = frame.PixelHeight;
            if (w <= 0 || h <= 0 || w > 256 || h > 256)
                return CurrentCursor;

            byte[] bgra = new byte[w * h * 4];
            frame.CopyPixels(bgra, w * 4, 0);

            int hx = Math.Clamp(hotX, 0, w - 1);
            int hy = Math.Clamp(hotY, 0, h - 1);

            var cursor = CreateNativeCursorFromBgra(bgra, w, h, hx, hy);
            if (cursor == null)
                return CurrentCursor;

            if (hash != 0)
            {
                if (_customCache.Count >= MaxCachedCursors && _cacheOrder.Count > 0)
                {
                    uint oldest = _cacheOrder[0];
                    _cacheOrder.RemoveAt(0);
                    if (_customCache.Remove(oldest, out var evicted) && !ReferenceEquals(evicted, _lastCustomCursor))
                    {
                        try { evicted.Dispose(); } catch { }
                    }
                }
                _customCache[hash] = cursor;
                _cacheOrder.Add(hash);
            }

            _lastCustomCursor = cursor;
            _hasCustomCursor = true;
            _lastSystemCursorId = 0;
            CurrentCursor = cursor;
            OpenUULogger.Shared.Debug("CURSOR", $"Client applied CUR_IMG hash={hash} {w}x{h} hot=({hx},{hy})");
            return CurrentCursor;
        }
        catch (Exception ex)
        {
            OpenUULogger.Shared.Warn("CURSOR", $"Client CUR_IMG decode failed: {ex.Message}");
            return CurrentCursor;
        }
    }

    internal static System.Windows.Input.Cursor? CreateNativeCursorFromBgra(byte[] bgra, int width, int height, int hotX, int hotY)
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

        IntPtr hbmColor = Win32Interop.CreateDIBSection(IntPtr.Zero, ref bmi, Win32Interop.DIB_RGB_COLORS, out IntPtr pBits, IntPtr.Zero, 0);
        if (hbmColor == IntPtr.Zero || pBits == IntPtr.Zero)
        {
            if (hbmColor != IntPtr.Zero) Win32Interop.DeleteObject(hbmColor);
            return null;
        }

        IntPtr hbmMask = IntPtr.Zero;
        try
        {
            Marshal.Copy(bgra, 0, pBits, bgra.Length);
            // Win32 CreateBitmap scanlines are WORD (16-bit) aligned; passing an explicit zeroed mask
            // guarantees defined bits (passing NULL leaves the monochrome mask uninitialized).
            int maskStride = ((width + 15) / 16) * 2;
            byte[] maskBits = new byte[maskStride * height];
            hbmMask = Win32Interop.CreateBitmap(width, height, 1, 1, maskBits);
            if (hbmMask == IntPtr.Zero)
                return null;

            var ii = new Win32Interop.ICONINFO
            {
                fIcon = false, // cursor (not icon) so xHotspot/yHotspot are honored
                xHotspot = hotX,
                yHotspot = hotY,
                hbmColor = hbmColor,
                hbmMask = hbmMask
            };

            IntPtr hCursor = Win32Interop.CreateIconIndirect(ref ii);
            if (hCursor == IntPtr.Zero)
                return null;

            var safeHandle = new SafeCursorHandle(hCursor);
            return CursorInteropHelper.Create(safeHandle);
        }
        finally
        {
            if (hbmMask != IntPtr.Zero) Win32Interop.DeleteObject(hbmMask);
            Win32Interop.DeleteObject(hbmColor);
        }
    }

    public void Reset()
    {
        CurrentCursor = System.Windows.Input.Cursors.Arrow;
        foreach (var cur in _customCache.Values)
        {
            try { cur.Dispose(); } catch { }
        }
        _customCache.Clear();
        _cacheOrder.Clear();
        _lastCustomCursor = null;
        _hasCustomCursor = false;
        _lastSystemCursorId = 0;
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        Reset();
    }

    private sealed class SafeCursorHandle : SafeHandleZeroOrMinusOneIsInvalid
    {
        public SafeCursorHandle(IntPtr handle) : base(ownsHandle: true)
        {
            SetHandle(handle);
        }

        protected override bool ReleaseHandle()
        {
            return Win32Interop.DestroyIcon(handle);
        }
    }
}
