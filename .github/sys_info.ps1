# Prints the CI runner's CPU and RAM capacity
if ($IsWindows) {
  Get-CimInstance Win32_Processor | Format-List Name, NumberOfCores, NumberOfLogicalProcessors, MaxClockSpeed, L2CacheSize, L3CacheSize
  $ramBytes = (Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory
} elseif ($IsMacOS) {
  sysctl -a | grep cpu | grep hw
  sysctl -a | grep brand_string
  sysctl -n hw.machine
  $ramBytes = [int64](sysctl -n hw.memsize)
} else {
  lscpu
  $ramBytes = [int64](Select-String -Path /proc/meminfo -Pattern '^MemTotal:\s+(\d+) kB').Matches[0].Groups[1].Value * 1KB
}
"RAM: {0:N1} GB" -f ($ramBytes / 1GB)
