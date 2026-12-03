[CmdletBinding()]
param(
    [string]$BuildDirectory,
    [string]$OutputDirectory,
    [string]$WixExecutable = 'wix'
)

$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).ProviderPath
if (-not $BuildDirectory) {
    $BuildDirectory = Join-Path $repoRoot 'build/windows-installer/release'
}
if (-not $OutputDirectory) {
    $OutputDirectory = Join-Path $repoRoot 'build'
}
$BuildDirectory = (Resolve-Path -LiteralPath $BuildDirectory).ProviderPath
$wixCommand = $null
if ($PSBoundParameters.ContainsKey('WixExecutable')) {
    $wixCommand = Get-Command -Name $WixExecutable -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $wixCommand) {
        throw "WiX executable '$WixExecutable' was not found. Set -WixExecutable to the path to wix.exe."
    }
} else {
    $wixCandidates = @('wix', (Join-Path $repoRoot 'build/installer-tools/wix/wix.exe'))
    if ($env:USERPROFILE) {
        $wixCandidates += Join-Path $env:USERPROFILE '.dotnet/tools/wix.exe'
    }
    foreach ($candidate in $wixCandidates) {
        $wixCommand = Get-Command -Name $candidate -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($wixCommand) { break }
    }
    if (-not $wixCommand) {
        throw 'WiX 5 was not found. From the repository root, run: dotnet tool install wix --tool-path ./build/installer-tools/wix --version 5.0.2'
    }
}
$wix = $wixCommand.Source
Write-Verbose "Using WiX at '$wix'."
$wixVersion = (& $wix --version | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or $wixVersion -notmatch '^(5\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?)(?:\+[^\s]+)?$') {
    throw "Expected WiX 5, found '$wixVersion'."
}
$uiExtension = 'WixToolset.UI.wixext'
$extensionVersion = $Matches[1]
$extensionDll = Join-Path $BuildDirectory ".wix/extensions/$uiExtension/$extensionVersion/wixext5/$uiExtension.dll"
if (-not (Test-Path -LiteralPath $extensionDll -PathType Leaf)) {
    Push-Location -LiteralPath $BuildDirectory
    try {
        & $wix extension add "$uiExtension/$extensionVersion"
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $extensionDll -PathType Leaf)) {
            throw "Unable to restore WiX UI extension $extensionVersion. Check access to NuGet."
        }
    } finally {
        Pop-Location
    }
}
$OutputDirectory = [IO.Directory]::CreateDirectory($OutputDirectory).FullName

function Assert-WindowsX64([string]$Filename) {
    $binary = [IO.BinaryReader]::new([IO.File]::OpenRead($Filename))
    try {
        $binary.BaseStream.Position = 0x3c
        $binary.BaseStream.Position = $binary.ReadInt32()
        if ($binary.ReadUInt32() -ne 0x4550 -or $binary.ReadUInt16() -ne 0x8664) {
            throw "Expected a Windows x64 executable: $Filename"
        }
    } finally {
        $binary.Dispose()
    }
}

$staging = Join-Path $BuildDirectory ('installer-stage-' + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($staging)
try {
    cmake --install $BuildDirectory --config Release --prefix $staging --component xlang_tools
    if ($LASTEXITCODE -ne 0) {
        throw "CMake installation failed with exit code $LASTEXITCODE."
    }

    foreach ($tool in 'x', 'xb', 'xc', 'xd', 'xf', 'xl') {
        Assert-WindowsX64 (Join-Path $staging "bin/$tool.exe")
    }
    $compiler = Join-Path $staging 'bin/xc.exe'
    $version = (& $compiler --version | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or $version -notmatch '^\d+\.\d+\.\d+$') {
        throw 'Unable to read a Windows Installer version from xc.'
    }

    $modules = @(Get-ChildItem -LiteralPath (Join-Path $staging 'lib/xlang') -Filter '*.x' -File | Sort-Object Name)
    if (-not $modules) {
        throw 'The xlang standard library is missing from the staged installation.'
    }
    $include = @('<Include xmlns="http://wixtoolset.org/schemas/v4/wxs">')
    foreach ($module in $modules) {
        $filename = [Security.SecurityElement]::Escape($module.Name)
        $include += '  <File Source="lib\xlang\' + $filename + '" />'
    }
    $include += '</Include>'
    [IO.File]::WriteAllLines((Join-Path $staging 'StandardModules.wxi'), $include)

    $licenses = [IO.Directory]::CreateDirectory((Join-Path $staging 'licenses')).FullName
    foreach ($library in 'CLI11', 'toml11', 'zlib') {
        Copy-Item -LiteralPath (Join-Path $repoRoot "3rd/$library/LICENSE") -Destination (Join-Path $licenses "$library.txt")
    }

    $licenseRtf = Join-Path $staging 'License.rtf'
    $licenseText = Get-Content -LiteralPath (Join-Path $staging 'LICENSE') | ForEach-Object {
        $_.Replace('\', '\\').Replace('{', '\{').Replace('}', '\}')
    }
    [IO.File]::WriteAllText($licenseRtf, ('{\rtf1\ansi ' + ($licenseText -join "\line `r`n") + '}'))

    $installer = Join-Path $OutputDirectory "xlang-tools-$version-windows-x64.msi"
    $wixArguments = @('build', (Join-Path $PSScriptRoot 'tools.wxs'), '-arch', 'x64', '-d', "XlangVersion=$version",
        '-d', "XlangLicense=$licenseRtf", '-ext', $extensionDll, '-b', $staging, '-i', $staging,
        '-dcl', 'high', '-pdbtype', 'none', '-o', $installer)
    & $wix @wixArguments
    if ($LASTEXITCODE -ne 0) {
        throw "WiX build failed with exit code $LASTEXITCODE."
    }
    Get-Item -LiteralPath $installer
} finally {
    $resolved = (Resolve-Path -LiteralPath $staging).ProviderPath
    if ([IO.Path]::GetDirectoryName($resolved) -eq $BuildDirectory -and
        -not ((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
