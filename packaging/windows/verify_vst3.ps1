param(
    [string]$BuildDir = "",
    [string]$ArtefactsDir = ""
)

$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..\..")).Path

if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = Join-Path $RepoRoot "build"
}
if ([string]::IsNullOrWhiteSpace($ArtefactsDir)) {
    $ArtefactsDir = Join-Path $BuildDir "YT2MP3_artefacts\Release"
}

$Vst3Dll = Join-Path $ArtefactsDir "VST3\YT2MP3.vst3\Contents\x86_64-win\YT2MP3.vst3"
$StandaloneExe = Join-Path $ArtefactsDir "Standalone\YT2MP3.exe"

if (-not (Test-Path $Vst3Dll)) {
    throw "Windows VST3 binary missing at: $Vst3Dll"
}
if (-not (Test-Path $StandaloneExe)) {
    throw "Windows Standalone binary missing at: $StandaloneExe"
}

$VerifierSource = @"
using System;
using System.Runtime.InteropServices;

public static class Vst3NativeVerifier
{
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    private static extern IntPtr LoadLibraryW(string lpLibFileName);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool FreeLibrary(IntPtr hModule);

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Ansi)]
    private static extern IntPtr GetProcAddress(IntPtr hModule, string procName);

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    [return: MarshalAs(UnmanagedType.I1)]
    private delegate bool ModuleEntryDelegate();

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate IntPtr GetPluginFactoryDelegate();

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate uint ReleaseDelegate(IntPtr self);

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    private delegate int CountClassesDelegate(IntPtr self);

    public static int Verify(string dllPath)
    {
        IntPtr module = LoadLibraryW(dllPath);
        if (module == IntPtr.Zero)
        {
            int err = Marshal.GetLastWin32Error();
            throw new InvalidOperationException("LoadLibraryW failed for " + dllPath + " (Win32 error " + err + ")");
        }

        try
        {
            IntPtr initPtr = GetProcAddress(module, "InitDll");
            IntPtr exitPtr = GetProcAddress(module, "ExitDll");
            IntPtr factoryFnPtr = GetProcAddress(module, "GetPluginFactory");

            if (initPtr == IntPtr.Zero || exitPtr == IntPtr.Zero || factoryFnPtr == IntPtr.Zero)
            {
                throw new InvalidOperationException("Missing required VST3 exports (InitDll/ExitDll/GetPluginFactory).");
            }

            var initDll = Marshal.GetDelegateForFunctionPointer<ModuleEntryDelegate>(initPtr);
            var exitDll = Marshal.GetDelegateForFunctionPointer<ModuleEntryDelegate>(exitPtr);
            var getFactory = Marshal.GetDelegateForFunctionPointer<GetPluginFactoryDelegate>(factoryFnPtr);

            if (!initDll())
            {
                throw new InvalidOperationException("VST3 InitDll() returned false.");
            }

            try
            {
                IntPtr factory = getFactory();
                if (factory == IntPtr.Zero)
                {
                    throw new InvalidOperationException("GetPluginFactory() returned null.");
                }

                IntPtr vtable = Marshal.ReadIntPtr(factory);
                // IPluginFactory vtable: [0] queryInterface, [1] addRef, [2] release, [3] getFactoryInfo, [4] countClasses
                IntPtr releasePtr = Marshal.ReadIntPtr(vtable, 2 * IntPtr.Size);
                IntPtr countClassesPtr = Marshal.ReadIntPtr(vtable, 4 * IntPtr.Size);

                var countClasses = Marshal.GetDelegateForFunctionPointer<CountClassesDelegate>(countClassesPtr);
                var release = Marshal.GetDelegateForFunctionPointer<ReleaseDelegate>(releasePtr);

                int classCount = countClasses(factory);
                release(factory);

                if (classCount <= 0)
                {
                    throw new InvalidOperationException("VST3 factory reported classCount=" + classCount);
                }

                return classCount;
            }
            finally
            {
                exitDll();
            }
        }
        finally
        {
            FreeLibrary(module);
        }
    }
}
"@

Add-Type -TypeDefinition $VerifierSource -Language CSharp
$classCount = [Vst3NativeVerifier]::Verify((Resolve-Path $Vst3Dll).Path)
Write-Host "Windows VST3 validation succeeded: $Vst3Dll (IPluginFactory exported classes: $classCount)"
