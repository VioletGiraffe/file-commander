# Fails if FileCommander.exe contains AVX code that runs without a check of the CPU. The image resizer can bring it in.
#
# The resizer runs its AVX and AVX2 kernels only after checking the CPU. But MSVC compiles their files, cimageresizer_simd_avx*.cpp, with
# /arch:AVX and /arch:AVX2, and that applies to everything in them: also to the inline functions that they share with other files, such as
# the copy constructor of std::exception. The other files contain the same functions compiled without AVX, and the linker keeps a single
# copy of each for the whole executable, from any of the files. If it keeps the AVX copy, code unrelated to the resizer executes AVX
# instructions without checking the CPU, and crashes on a CPU that lacks them.
#
# No launch or test on a CI runner can detect that: their CPUs have AVX. Any edit or compiler update can change which copy is kept.
# The linker's map file tells which object file each function came from.
#
# Requires a release build, and dumpbin on PATH.

param(
	[string]$MapFile = 'bin\release\FileCommander.map',
	[string]$ObjectDirectory = 'build\release\image-processing'
)

$ErrorActionPreference = 'Stop'

# "<function> <object file>" of every function with AVX code in the AVX objects, except the kernels
$sharedAvxFunctions = [Collections.Generic.HashSet[string]]::new()
$avxObjects = (Get-ChildItem $ObjectDirectory -Filter 'cimageresizer_simd_avx*.obj').Name
if (-not $avxObjects) { throw "No AVX objects of the resizer in $ObjectDirectory" }
foreach ($object in $avxObjects)
{
	$disassembly = dumpbin /nologo /disasm:nobytes (Join-Path $ObjectDirectory $object)
	if ($LASTEXITCODE) { throw "dumpbin failed on $object" }

	$functionName = $null
	$kernelsHaveAvxCode = $false
	foreach ($line in $disassembly)
	{
		# "<mangled name> (<readable name>):" starts a function, "$LN<number>:" is a label inside one
		if ($line -match '^([^\s$]\S*).*:$') { $functionName = $Matches[1].TrimEnd(':') }
		# AVX instructions start with v. The others listed are BMI instructions, which /arch:AVX2 allows too; CPUs without AVX2 lack them.
		elseif ($line -match '^\s+[0-9A-F]+: (v[a-z0-9]+|andn|bextr|blsi|blsmsk|blsr|bzhi|mulx|rorx|sarx|shlx|shrx)\b')
		{
			# The kernels are in the namespaces ImageProcessing::Detail::Avx and Avx2, which only the AVX objects define
			if ($functionName -match '@Avx\w*@Detail@ImageProcessing@@') { $kernelsHaveAvxCode = $true }
			else { $sharedAvxFunctions.Add("$functionName $object") | Out-Null }
		}
	}
	if (-not $kernelsHaveAvxCode) { throw "No AVX code recognized in the kernels in ${object}: has dumpbin's output format changed?" }
}

$linkedAvxObjects = [Collections.Generic.HashSet[string]]::new()
$linkedSharedAvxFunctions = @()
foreach ($line in [IO.File]::ReadLines((Resolve-Path $MapFile).Path))
{
	# "<section:offset> <mangled name> <address> [f] [i] [<library>:]<object file>"
	if ($line -notmatch '^\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s.*[\s:](cimageresizer_simd_avx\w*\.obj)\s*$') { continue }
	$linkedAvxObjects.Add($Matches[2]) | Out-Null
	if ($sharedAvxFunctions.Contains("$($Matches[1]) $($Matches[2])")) { $linkedSharedAvxFunctions += "$($Matches[1]) from $($Matches[2])" }
}
foreach ($object in $avxObjects)
{
	if (-not $linkedAvxObjects.Contains($object)) { throw "Nothing from $object in ${MapFile}: is the resizer still linked in, or has the map's format changed?" }
}

if ($linkedSharedAvxFunctions)
{
	Write-Host '::error::FileCommander.exe can crash on a CPU without AVX: it has AVX copies of shared functions. .github/check_avx_functions.ps1 explains.'
	$linkedSharedAvxFunctions
	exit 1
}
"OK: the linker took none of the resizer's $($sharedAvxFunctions.Count) AVX copies of shared functions:"
$sharedAvxFunctions
exit 0
