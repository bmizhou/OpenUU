using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;

namespace OpenUU.Service;

using OpenUU.Shared;

/// <summary>
/// Headless user-session WGC capture helper entry point (<c>OpenUU.exe --wgc-helper</c>).
/// Spawned on-demand by the Session-1 <c>SYSTEM</c> <c>--service-host</c> under the logged-in user's token
/// so Windows.Graphics.Capture (<c>CreateForMonitor</c>) runs outside <c>SYSTEM</c> and streams frames
/// into the ACL-hardened Seqlock shared memory created by <c>--service-host</c>.
/// </summary>
public static class WgcUserHelperRunner
{
    public static int Run(string[] args)
    {
        try
        {
            Win32Interop.SetProcessDpiAwarenessContext(Win32Interop.DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
        catch
        {
        }

        string? shmName = ParseFlag(args, "--shm");
        string? parentPidStr = ParseFlag(args, "--parent-pid");
        uint parentPid = 0;
        if (!string.IsNullOrWhiteSpace(parentPidStr))
            uint.TryParse(parentPidStr, out parentPid);

        if (string.IsNullOrWhiteSpace(shmName))
            return 1;

        try
        {
            return OpenUUNativeMethods.openuu_wgc_helper_run(shmName, parentPid);
        }
        catch
        {
            return 3;
        }
    }

    private static string? ParseFlag(string[] args, string flag)
    {
        for (int i = 0; i + 1 < args.Length; i++)
        {
            if (string.Equals(args[i], flag, StringComparison.OrdinalIgnoreCase))
                return args[i + 1];
        }
        return null;
    }
}

/// <summary>
/// Supervises the on-demand user-session <c>OpenUU.exe --wgc-helper</c> child process when full-desktop
/// capture runs inside the <c>NT AUTHORITY\SYSTEM</c> <c>--service-host</c>.
/// <list type="bullet">
///   <item><description>Spawns <c>--wgc-helper</c> via <c>WTSQueryUserToken</c> + <c>CreateProcessAsUserW</c> on <c>winsta0\default</c>.</description></item>
///   <item><description>Attaches the child to a <c>JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE</c> Job Object before resuming so no orphan process can ever survive.</description></item>
///   <item><description>Automatically detaches SHM when no user is logged in (pre-login Winlogon) and re-attaches with the new user's SID upon login or user switch.</description></item>
/// </list>
/// </summary>
public sealed class WgcUserHelperBridge : IDisposable
{
    private const uint TOKEN_ALL_ACCESS = 0xF01FF;
    private const uint MAXIMUM_ALLOWED = 0x02000000;
    private const int SecurityImpersonation = 2;
    private const int TokenPrimary = 1;
    private const int TokenUser = 1;
    private const uint SE_PRIVILEGE_ENABLED = 0x00000002;

    private const uint NORMAL_PRIORITY_CLASS = 0x00000020;
    private const uint CREATE_SUSPENDED = 0x00000004;
    private const uint CREATE_NO_WINDOW = 0x08000000;
    private const uint CREATE_UNICODE_ENVIRONMENT = 0x00000400;
    private const int STARTF_USESHOWWINDOW = 0x00000001;
    private const short SW_HIDE = 0;

    private const uint WAIT_OBJECT_0 = 0x00000000;
    private const uint INVALID_SESSION_ID = 0xFFFFFFFF;
    private const int JobObjectExtendedLimitInformation = 9;
    private const uint JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x00002000;

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct STARTUPINFOW
    {
        public int cb;
        public string? lpReserved;
        public string? lpDesktop;
        public string? lpTitle;
        public int dwX;
        public int dwY;
        public int dwXSize;
        public int dwYSize;
        public int dwXCountChars;
        public int dwYCountChars;
        public int dwFillAttribute;
        public int dwFlags;
        public short wShowWindow;
        public short cbReserved2;
        public IntPtr lpReserved2;
        public IntPtr hStdInput;
        public IntPtr hStdOutput;
        public IntPtr hStdError;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PROCESS_INFORMATION
    {
        public IntPtr hProcess;
        public IntPtr hThread;
        public uint dwProcessId;
        public uint dwThreadId;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct LUID
    {
        public uint LowPart;
        public int HighPart;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    private struct TOKEN_PRIVILEGES
    {
        public uint PrivilegeCount;
        public LUID Luid;
        public uint Attributes;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SID_AND_ATTRIBUTES
    {
        public IntPtr Sid;
        public uint Attributes;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct JOBOBJECT_BASIC_LIMIT_INFORMATION
    {
        public long PerProcessUserTimeLimit;
        public long PerJobUserTimeLimit;
        public uint LimitFlags;
        public UIntPtr MinimumWorkingSetSize;
        public UIntPtr MaximumWorkingSetSize;
        public uint ActiveProcessLimit;
        public UIntPtr Affinity;
        public uint PriorityClass;
        public uint SchedulingClass;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct IO_COUNTERS
    {
        public ulong ReadOperationCount;
        public ulong WriteOperationCount;
        public ulong OtherOperationCount;
        public ulong ReadTransferCount;
        public ulong WriteTransferCount;
        public ulong OtherTransferCount;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct JOBOBJECT_EXTENDED_LIMIT_INFORMATION
    {
        public JOBOBJECT_BASIC_LIMIT_INFORMATION BasicLimitInformation;
        public IO_COUNTERS IoInfo;
        public UIntPtr ProcessMemoryLimit;
        public UIntPtr JobMemoryLimit;
        public UIntPtr PeakProcessMemoryUsed;
        public UIntPtr PeakJobMemoryUsed;
    }

    [DllImport("kernel32.dll")]
    private static extern IntPtr GetCurrentProcess();

    [DllImport("kernel32.dll")]
    private static extern uint WTSGetActiveConsoleSessionId();

    [DllImport("wtsapi32.dll", SetLastError = true)]
    private static extern bool WTSQueryUserToken(uint sessionId, out IntPtr phToken);

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool OpenProcessToken(IntPtr processHandle, uint desiredAccess, out IntPtr tokenHandle);

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool GetTokenInformation(
        IntPtr tokenHandle,
        int tokenInformationClass,
        IntPtr tokenInformation,
        uint tokenInformationLength,
        out uint returnLength
    );

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool DuplicateTokenEx(
        IntPtr hExistingToken,
        uint dwDesiredAccess,
        IntPtr lpTokenAttributes,
        int impersonationLevel,
        int tokenType,
        out IntPtr phNewToken
    );

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool LookupPrivilegeValueW(string? lpSystemName, string lpName, out LUID lpLuid);

    [DllImport("advapi32.dll", SetLastError = true)]
    private static extern bool AdjustTokenPrivileges(
        IntPtr tokenHandle,
        [MarshalAs(UnmanagedType.Bool)] bool disableAllPrivileges,
        ref TOKEN_PRIVILEGES newState,
        uint bufferLength,
        IntPtr previousState,
        IntPtr returnLength
    );

    [DllImport("userenv.dll", SetLastError = true)]
    private static extern bool CreateEnvironmentBlock(
        out IntPtr lpEnvironment,
        IntPtr hToken,
        [MarshalAs(UnmanagedType.Bool)] bool bInherit
    );

    [DllImport("userenv.dll", SetLastError = true)]
    private static extern bool DestroyEnvironmentBlock(IntPtr lpEnvironment);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool CreateProcessAsUserW(
        IntPtr hToken,
        string? lpApplicationName,
        StringBuilder lpCommandLine,
        IntPtr lpProcessAttributes,
        IntPtr lpThreadAttributes,
        [MarshalAs(UnmanagedType.Bool)] bool bInheritHandles,
        uint dwCreationFlags,
        IntPtr lpEnvironment,
        string? lpCurrentDirectory,
        ref STARTUPINFOW lpStartupInfo,
        out PROCESS_INFORMATION lpProcessInformation
    );

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateJobObjectW(IntPtr lpJobAttributes, string? lpName);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetInformationJobObject(
        IntPtr hJob,
        int jobObjectInformationClass,
        ref JOBOBJECT_EXTENDED_LIMIT_INFORMATION lpJobObjectInformation,
        uint cbJobObjectInformationLength
    );

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool AssignProcessToJobObject(IntPtr hJob, IntPtr hProcess);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint ResumeThread(IntPtr hThread);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint WaitForSingleObject(IntPtr hHandle, uint dwMilliseconds);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool TerminateProcess(IntPtr hProcess, uint uExitCode);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool CloseHandle(IntPtr hObject);

    private static int _shmSeq;
    private static bool _privilegesEnabled;

    private IntPtr _capturerHandle;
    private IntPtr _jobHandle;
    private IntPtr _helperProcessHandle;
    private uint _helperPid;
    private string? _activeUserSid;
    private long _lastSpawnAttemptMs;
    private bool _disposed;

    public WgcUserHelperBridge(IntPtr desktopCapturer)
    {
        _capturerHandle = desktopCapturer;
        EnsurePrivilegesOnce();
        _jobHandle = CreateKillOnCloseJob();
    }

    /// <summary>
    /// Must be called on the same thread that invokes <c>openuu_desktop_capturer_grab_bgra</c>
    /// (periodically, e.g. every ~1s, and once on stream start).
    /// </summary>
    public void Maintain()
    {
        if (_disposed || _capturerHandle == IntPtr.Zero) return;

        uint sessionId = ResolveOwnOrConsoleSessionId();
        if (sessionId == 0 || sessionId == INVALID_SESSION_ID)
        {
            StopHelperAndDetachShm();
            return;
        }

        if (!WTSQueryUserToken(sessionId, out IntPtr hUserToken) || hUserToken == IntPtr.Zero)
        {
            // No user logged in (pre-login Winlogon screen or after sign-out): stay in SYSTEM GDI mode.
            if (_helperProcessHandle != IntPtr.Zero || _activeUserSid != null)
            {
                StopHelperAndDetachShm();
            }
            return;
        }

        try
        {
            string? userSid = TryExtractTokenUserSid(hUserToken);
            bool helperAlive = IsHelperAlive();

            if (helperAlive && string.Equals(_activeUserSid, userSid, StringComparison.OrdinalIgnoreCase))
            {
                return; // Active helper matches the logged-in user
            }

            long nowMs = Environment.TickCount64;
            if (!helperAlive && _lastSpawnAttemptMs != 0 && nowMs - _lastSpawnAttemptMs < 1500)
            {
                return; // Brief respawn backoff
            }

            StopHelperAndDetachShm();
            _lastSpawnAttemptMs = nowMs;

            int seq = Interlocked.Increment(ref _shmSeq);
            string shmName = $@"Local\OpenUU_WgcBridge_SHM_{Environment.ProcessId}_{seq}";

            int attachRc = OpenUUNativeMethods.openuu_desktop_capturer_attach_shm(_capturerHandle, shmName, userSid);
            if (attachRc != 0)
            {
                OpenUULogger.Shared.Warn("CAPTURE", $"wgc_helper attach_shm failed rc={attachRc}");
                return;
            }

            if (LaunchUserWgcHelper(hUserToken, shmName, out IntPtr hProc, out uint pid))
            {
                _helperProcessHandle = hProc;
                _helperPid = pid;
                _activeUserSid = userSid;
                OpenUULogger.Shared.Info("CAPTURE", $"wgc_helper started pid={pid} session={sessionId}");
            }
            else
            {
                OpenUUNativeMethods.openuu_desktop_capturer_attach_shm(_capturerHandle, null, null);
            }
        }
        finally
        {
            CloseHandle(hUserToken);
        }
    }

    private bool IsHelperAlive()
    {
        if (_helperProcessHandle == IntPtr.Zero) return false;
        uint wr = WaitForSingleObject(_helperProcessHandle, 0);
        if (wr == WAIT_OBJECT_0)
        {
            CloseHandle(_helperProcessHandle);
            _helperProcessHandle = IntPtr.Zero;
            _helperPid = 0;
            return false;
        }
        return true;
    }

    private void StopHelperAndDetachShm()
    {
        // Signal stopRequested=1 via SHM detach first so helper exits gracefully
        if (_capturerHandle != IntPtr.Zero)
        {
            try { OpenUUNativeMethods.openuu_desktop_capturer_attach_shm(_capturerHandle, null, null); }
            catch { }
        }

        if (_helperProcessHandle != IntPtr.Zero)
        {
            if (WaitForSingleObject(_helperProcessHandle, 800) != WAIT_OBJECT_0)
            {
                TerminateProcess(_helperProcessHandle, 0);
                WaitForSingleObject(_helperProcessHandle, 500);
            }
            CloseHandle(_helperProcessHandle);
            _helperProcessHandle = IntPtr.Zero;
            _helperPid = 0;
        }
        _activeUserSid = null;
    }

    private bool LaunchUserWgcHelper(IntPtr hUserToken, string shmName, out IntPtr hProcess, out uint pid)
    {
        hProcess = IntPtr.Zero;
        pid = 0;

        string exePath = Environment.ProcessPath ?? Path.Combine(AppContext.BaseDirectory, "OpenUU.exe");
        if (!File.Exists(exePath))
            return false;
        string workDir = Path.GetDirectoryName(exePath) ?? AppContext.BaseDirectory;

        IntPtr hPrimaryToken = IntPtr.Zero;
        IntPtr lpEnv = IntPtr.Zero;
        try
        {
            if (!DuplicateTokenEx(
                    hUserToken,
                    MAXIMUM_ALLOWED,
                    IntPtr.Zero,
                    SecurityImpersonation,
                    TokenPrimary,
                    out hPrimaryToken))
            {
                OpenUULogger.Shared.Warn("CAPTURE", $"wgc_helper DuplicateTokenEx failed win32={Marshal.GetLastWin32Error()}");
                return false;
            }

            uint creationFlags = NORMAL_PRIORITY_CLASS | CREATE_NO_WINDOW | CREATE_SUSPENDED;
            if (CreateEnvironmentBlock(out lpEnv, hPrimaryToken, false) && lpEnv != IntPtr.Zero)
            {
                creationFlags |= CREATE_UNICODE_ENVIRONMENT;
            }

            var si = new STARTUPINFOW
            {
                cb = Marshal.SizeOf<STARTUPINFOW>(),
                lpDesktop = @"winsta0\default",
                dwFlags = STARTF_USESHOWWINDOW,
                wShowWindow = SW_HIDE
            };

            var cmdLine = new StringBuilder(
                $"\"{exePath}\" --wgc-helper --shm \"{shmName}\" --parent-pid {Environment.ProcessId}");

            if (!CreateProcessAsUserW(
                    hPrimaryToken,
                    exePath,
                    cmdLine,
                    IntPtr.Zero,
                    IntPtr.Zero,
                    false,
                    creationFlags,
                    lpEnv,
                    workDir,
                    ref si,
                    out var pi))
            {
                OpenUULogger.Shared.Warn("CAPTURE", $"wgc_helper CreateProcessAsUserW failed win32={Marshal.GetLastWin32Error()}");
                return false;
            }

            if (_jobHandle != IntPtr.Zero)
            {
                AssignProcessToJobObject(_jobHandle, pi.hProcess);
            }
            ResumeThread(pi.hThread);
            CloseHandle(pi.hThread);

            hProcess = pi.hProcess;
            pid = pi.dwProcessId;
            return true;
        }
        finally
        {
            if (lpEnv != IntPtr.Zero) DestroyEnvironmentBlock(lpEnv);
            if (hPrimaryToken != IntPtr.Zero) CloseHandle(hPrimaryToken);
        }
    }

    private static uint ResolveOwnOrConsoleSessionId()
    {
        try
        {
            int ownSid = Process.GetCurrentProcess().SessionId;
            if (ownSid > 0) return (uint)ownSid;
        }
        catch
        {
        }
        return WTSGetActiveConsoleSessionId();
    }

    private static string? TryExtractTokenUserSid(IntPtr hToken)
    {
        GetTokenInformation(hToken, TokenUser, IntPtr.Zero, 0, out uint needed);
        if (needed == 0 || needed > 4096) return null;
        IntPtr buf = Marshal.AllocHGlobal((int)needed);
        try
        {
            if (!GetTokenInformation(hToken, TokenUser, buf, needed, out _))
                return null;
            var tu = Marshal.PtrToStructure<SID_AND_ATTRIBUTES>(buf);
            if (tu.Sid == IntPtr.Zero) return null;
            return new SecurityIdentifier(tu.Sid).Value;
        }
        catch
        {
            return null;
        }
        finally
        {
            Marshal.FreeHGlobal(buf);
        }
    }

    private static IntPtr CreateKillOnCloseJob()
    {
        IntPtr hJob = CreateJobObjectW(IntPtr.Zero, null);
        if (hJob == IntPtr.Zero) return IntPtr.Zero;

        var info = new JOBOBJECT_EXTENDED_LIMIT_INFORMATION();
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(
                hJob,
                JobObjectExtendedLimitInformation,
                ref info,
                (uint)Marshal.SizeOf<JOBOBJECT_EXTENDED_LIMIT_INFORMATION>()))
        {
            CloseHandle(hJob);
            return IntPtr.Zero;
        }
        return hJob;
    }

    private static void EnsurePrivilegesOnce()
    {
        if (_privilegesEnabled) return;
        _privilegesEnabled = true;
        TryEnablePrivilege("SeTcbPrivilege");
        TryEnablePrivilege("SeAssignPrimaryTokenPrivilege");
        TryEnablePrivilege("SeIncreaseQuotaPrivilege");
    }

    private static void TryEnablePrivilege(string privilegeName)
    {
        try
        {
            if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ALL_ACCESS, out IntPtr hToken))
                return;
            try
            {
                if (!LookupPrivilegeValueW(null, privilegeName, out var luid))
                    return;
                var tp = new TOKEN_PRIVILEGES
                {
                    PrivilegeCount = 1,
                    Luid = luid,
                    Attributes = SE_PRIVILEGE_ENABLED
                };
                AdjustTokenPrivileges(hToken, false, ref tp, 0, IntPtr.Zero, IntPtr.Zero);
            }
            finally
            {
                CloseHandle(hToken);
            }
        }
        catch
        {
        }
    }

    public void Dispose()
    {
        if (_disposed) return;
        _disposed = true;
        StopHelperAndDetachShm();
        if (_jobHandle != IntPtr.Zero)
        {
            CloseHandle(_jobHandle);
            _jobHandle = IntPtr.Zero;
        }
        _capturerHandle = IntPtr.Zero;
    }
}
