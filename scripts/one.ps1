# Runs one command while no other agent on this PC is building: one.ps1 blood test packages/net
$m = [Threading.Mutex]::new($false, 'Global\MarrowBuild')
try { [void]$m.WaitOne() } catch [Threading.AbandonedMutexException] {}
try { & $args[0] @($args | Select-Object -Skip 1); $code = $LASTEXITCODE } finally { $m.ReleaseMutex() }
exit $code
