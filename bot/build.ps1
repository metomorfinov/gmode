param([switch]$Fresh)

$installer = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$env:Path = "$installer;" + $env:Path + ";" + [Environment]::GetEnvironmentVariable("Path", "User")
$vs = & vswhere.exe -latest -products * -property installationPath
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=x64 -host_arch=x64" | Out-Null
$env:GEODE_SDK = [Environment]::GetEnvironmentVariable("GEODE_SDK", "User")
$env:CPM_SOURCE_CACHE = [Environment]::GetEnvironmentVariable("CPM_SOURCE_CACHE", "User")
$clang = "C:/Program Files/LLVM/bin/clang-cl.exe"

$configure = @("-S", $PSScriptRoot, "-B", "$PSScriptRoot\build", "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
    "-DCMAKE_C_COMPILER=$clang", "-DCMAKE_CXX_COMPILER=$clang", "-DFMT_MODULE=OFF")
if ($Fresh) { $configure += "--fresh" }
cmake @configure
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build "$PSScriptRoot\build"
exit $LASTEXITCODE
