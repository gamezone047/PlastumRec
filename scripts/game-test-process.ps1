# GetExitCodeProcess may return zero while DLL detach still holds the process
# open. Wait on the native process object, rather than relying on HasExited.
if (!('PlastumRecFixtureProcess' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class PlastumRecFixtureProcess {
    [DllImport("kernel32.dll", SetLastError=true)] public static extern uint WaitForSingleObject(IntPtr process, uint milliseconds);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool GetExitCodeProcess(IntPtr process, out uint code);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool TerminateProcess(IntPtr process, uint code);
}
'@
}
function Complete-GameTestFixture {
    param([System.Diagnostics.Process]$Process)
    $handle = $Process.Handle
    $status = [PlastumRecFixtureProcess]::WaitForSingleObject($handle,0)
    if ($status -eq 258) {
        try { [void]$Process.CloseMainWindow() } catch { }
        $status = [PlastumRecFixtureProcess]::WaitForSingleObject($handle,5000)
    }
    if ($status -eq 258) {
        [uint32]$exitCode=0
        [void][PlastumRecFixtureProcess]::GetExitCodeProcess($handle,[ref]$exitCode)
        $killed = [PlastumRecFixtureProcess]::TerminateProcess($handle,1)
        $after = [PlastumRecFixtureProcess]::WaitForSingleObject($handle,5000)
        throw "Owned fixture $($Process.Id) did not finish process shutdown (exit code $exitCode). Forced cleanup=$killed, wait result=$after."
    }
    if ($status -ne 0) { throw "Could not verify owned fixture process exit: wait result $status." }
    [uint32]$exitCode=0
    if (![PlastumRecFixtureProcess]::GetExitCodeProcess($handle,[ref]$exitCode) -or $exitCode -ne 0) {
        throw "Owned fixture process exited unsuccessfully: $exitCode."
    }
    Write-Output "Owned fixture $($Process.Id) completed process shutdown."
}
