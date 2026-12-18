param([ValidateSet('Debug','Release')] [string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
$bin = (Resolve-Path "$PSScriptRoot\..\out\$Configuration").Path
$cli = Join-Path $bin 'SQInstaller.exe'
$id = 'SQ.Test.' + [guid]::NewGuid().ToString('N')
$work = Join-Path $bin $id
$source = Join-Path $work '发布 日本語'
$target = Join-Path $work '安装 テスト'
$project = Join-Path $work '测试.ninainstaller'
$setup = Join-Path $work 'dist\Setup.exe'
$key = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\$id"
$link = Join-Path ([Environment]::GetFolderPath('Programs')) "$id.lnk"
$remove = Join-Path $target 'Uninstall.exe'

function Assert-Result($Condition, $Context) {
    if (!$Condition) { throw "FAIL $Context ($work)" }
}
function Invoke-TestApp([string]$Exe, [string]$Arguments, [int]$Expected = 0) {
    $proc = Start-Process -FilePath $Exe -ArgumentList $Arguments -PassThru -WindowStyle Hidden
    if (!$proc.WaitForExit(60000)) { throw "Timeout $Exe" }
    Assert-Result ($proc.ExitCode -eq $Expected) "$Exe returned $($proc.ExitCode), expected $Expected"
}
function Invoke-TestBuild {
    & $cli build $project
    Assert-Result ($LASTEXITCODE -eq 0) 'build'
}
function Write-TestProject {
    $config | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath $project -Encoding utf8
}
function Test-InvalidPackage([byte[]]$Bytes) {
    $bad = Join-Path $work ("invalid-" + [guid]::NewGuid().ToString('N') + ".exe")
    [IO.File]::WriteAllBytes($bad, $Bytes)
    & $cli inspect $bad 2>$null
    Assert-Result ($LASTEXITCODE -eq 3) 'inspect rejected corrupt package'
    Invoke-TestApp $bad "--silent --directory `"$target`"" 3
    Assert-Result (!(Test-Path -LiteralPath $target)) 'corrupt package made no changes'
}

& "$bin\SQTests.exe"
Assert-Result ($LASTEXITCODE -eq 0) 'NinaUI controls and project round trip'
New-Item -ItemType Directory -Path "$source\资源" | Out-Null
Copy-Item "$bin\publish\HelloNina.exe" "$source\主程序.exe"
[IO.File]::WriteAllBytes("$source\资源\空.dat", [byte[]]@())
$random = [byte[]]::new(800000)
[Security.Cryptography.RandomNumberGenerator]::Fill($random)
[IO.File]::WriteAllBytes("$source\资源\原始.bin", $random)
Set-Content "$source\资源\debug.pdb" 'excluded'
New-Item -ItemType Directory -Path "$source\缓存" | Out-Null
Set-Content "$source\缓存\temp.txt" 'excluded'
$config = Get-Content -Raw -Encoding utf8 "$PSScriptRoot\..\examples\HelloNina\HelloNina.ninainstaller" | ConvertFrom-Json
$config.application.id = $id
$config.application.name = $id
$config.application.entryPoint = '主程序.exe'
$config.package.source = $source
$config.package.output = $setup
$config.package | Add-Member -NotePropertyName exclude -NotePropertyValue @('*.pdb','缓存')
# 用非正方形小图测试三条真实 WIC 解码路径，项目和安装包均不依赖外部图片文件。
Add-Type -AssemblyName System.Drawing
$config | Add-Member -NotePropertyName branding -NotePropertyValue @{ iconData='AAAA' }
$config | Add-Member -NotePropertyName legal -NotePropertyValue @{
    licenseText="测试许可证`n第二行"; agreementTitle="隐私政策"; agreementText="隐私政策`r`nプライバシー"
}
$config.installation | Add-Member -NotePropertyName directory -NotePropertyValue "%LOCALAPPDATA%\Programs\$id-测试"
$config.installation.allowCustomDirectory = $false
Write-TestProject
& $cli validate $project 2>$null
Assert-Result ($LASTEXITCODE -eq 2) 'invalid image rejected'
$bitmap = [Drawing.Bitmap]::new(9, 17)
try {
    $bitmap.SetPixel(3, 9, [Drawing.Color]::Crimson)
    foreach ($format in @('Bmp','Jpeg','Png')) {
        $stream = [IO.MemoryStream]::new()
        try {
            $bitmap.Save($stream, [Drawing.Imaging.ImageFormat]::$format)
            $config.branding.iconData = [Convert]::ToBase64String($stream.ToArray())
        } finally { $stream.Dispose() }
        Write-TestProject
        & $cli validate $project
        Assert-Result ($LASTEXITCODE -eq 0) "$format decoding"
    }
} finally { $bitmap.Dispose() }
Invoke-TestBuild
$info = & $cli inspect $setup | ConvertFrom-Json
Assert-Result ($info.branding.iconData -ceq $config.branding.iconData -and
    $info.legal.licenseText -ceq $config.legal.licenseText -and
    $info.legal.agreementTitle -ceq $config.legal.agreementTitle -and
    $info.legal.agreementText -ceq $config.legal.agreementText) 'embedded image and documents'
$locked = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) "Programs\$id-测试"
Invoke-TestApp $setup '--silent' 2
Invoke-TestApp $setup "--silent --accept-terms --directory `"$target`"" 2
Assert-Result (!(Test-Path $target) -and !(Test-Path $locked) -and !(Test-Path $key)) 'no implicit acceptance or override'
Invoke-TestApp $setup '--silent --accept-terms'
Assert-Result (Test-Path "$locked\主程序.exe") 'configured install subdirectory'
Invoke-TestApp "$locked\Uninstall.exe" '--silent'
Assert-Result (!(Test-Path $locked) -and !(Test-Path $key)) 'terms package removed'
Write-Output 'PASS PNG, JPEG, BMP, embedded terms, consent, locked directory'
$config.PSObject.Properties.Remove('branding')
$config.PSObject.Properties.Remove('legal')
$config.installation.PSObject.Properties.Remove('directory')
$config.installation.allowCustomDirectory = $true
Write-TestProject
& $cli validate $project
Assert-Result ($LASTEXITCODE -eq 0) 'validate'
Invoke-TestBuild
$info = & $cli inspect $setup | ConvertFrom-Json
Assert-Result ($info.files.Count -eq 4) 'inspect'
$aligned = [IO.File]::ReadAllBytes($setup)
# 只模拟 PE 安全目录和对齐位置，不伪造签名或更改系统证书。
$security = [BitConverter]::ToInt32($aligned, 60) + 24 + 112 + 4 * 8
$start = [int](($aligned.Length + 7) -band -8)
[Array]::Resize[byte]([ref]$aligned, ($start + 16))
[BitConverter]::GetBytes($start).CopyTo($aligned, $security)
[BitConverter]::GetBytes([int]16).CopyTo($aligned, ($security + 4))
$fixture = Join-Path $work 'cert-layout.bin'
[IO.File]::WriteAllBytes($fixture, $aligned)
& $cli inspect $fixture | Out-Null
Assert-Result ($LASTEXITCODE -eq 0) 'certificate table layout'
$bytes = [IO.File]::ReadAllBytes($setup)
$footer = $bytes.Length - 112
$bytes[$footer-1] = $bytes[$footer-1] -bxor 1
Test-InvalidPackage $bytes
$bytes = [IO.File]::ReadAllBytes($setup)
[Array]::Fill[byte]($bytes, 255, ($footer+16), 8)
Test-InvalidPackage $bytes
# 重算清单摘要，验证安全边界不依赖摘要保密。
$bytes = [IO.File]::ReadAllBytes($setup)
$offset = [int][BitConverter]::ToUInt64($bytes, $footer+16)
$size = [int][BitConverter]::ToUInt64($bytes, $footer+24)
$text = [Text.Encoding]::UTF8.GetString($bytes, $offset, $size)
foreach ($path in @('../outside.bin','C:/outside.bin','evil:alias.bin','AUX/hidden.bin')) {
    $new = [Text.Encoding]::UTF8.GetBytes($text.Replace('资源\\原始.bin',$path))
    # 测试清单必须保持原字节数，才能排除偏移错误的干扰。
    $pad = $size - $new.Length
    Assert-Result ($pad -ge 0 -and $new.Length -ne 0 -and $text.Contains('资源\\原始.bin')) 'fixture'
    $new.CopyTo($bytes, $offset)
    [Array]::Fill[byte]($bytes, 32, ($offset+$new.Length), $pad)
    $hash = [Security.Cryptography.SHA256]::HashData([byte[]]$bytes[$offset..($offset+$size-1)])
    $hash.CopyTo($bytes, $footer+80)
    Test-InvalidPackage $bytes
    Assert-Result (!(Test-Path "$work\outside.bin")) 'outside file'
}
Write-Output 'PASS package integrity, offsets, path rules'
Assert-Result (!(Test-Path $key) -and !(Test-Path $link)) 'unique test identity'
try {
    Invoke-TestApp $setup "--silent --directory `"$target`" --log `"$work\install.log`""
    Assert-Result ((Get-ItemProperty $key).InstallLocation -eq $target) 'HKCU registration'
    Assert-Result ((Get-ItemProperty $key).QuietUninstallString -eq "`"$remove`" --silent") 'quiet uninstall command'
    Assert-Result (Test-Path $link) 'start menu'
    Assert-Result (!(Test-Path "$target\缓存") -and !(Test-Path "$target\资源\debug.pdb")) 'exclusions'
    Assert-Result ((Get-FileHash "$target\资源\原始.bin").Hash -eq (Get-FileHash "$source\资源\原始.bin").Hash) 'stream'
    Invoke-TestApp "$target\主程序.exe" '--smoke'
    # 相同 ID 只允许原地更新或修复。
    $originalVersion = $config.application.version
    $originalHash = (Get-FileHash "$target\主程序.exe").Hash
    Set-Content "$target\资源\空.dat" 'changed'
    Set-Content "$target\用户.ini" 'custom'
    $config.shortcuts.startMenu = $false
    foreach ($candidate in @('0.9.0',$originalVersion,'1.1.0')) {
        $second = Join-Path $work "second-$candidate"
        $setup = Join-Path $work "dist\Setup-$candidate.exe"
        $config.package.output = $setup
        $config.application.version = $candidate
        Write-TestProject
        Invoke-TestBuild
        if ($candidate -eq $originalVersion) { Remove-Item -LiteralPath "$target\主程序.exe" }
        $expected = if ($candidate -eq '0.9.0') { 5 } else { 0 }
        $installedVersion = if ($expected) { $originalVersion } else { $candidate }
        Invoke-TestApp $setup "--silent --directory `"$target`" --log `"$work\existing-$candidate.log`"" $expected
        Invoke-TestApp $setup "--silent --directory `"$second`" --log `"$work\other-$candidate.log`"" 5
        Assert-Result (!(Test-Path $second) -and (Test-Path $link) -and
            (Get-ItemProperty $key).DisplayVersion -eq $installedVersion -and
            (Get-Content "$target\用户.ini") -eq 'custom' -and
            (Get-Content "$target\资源\空.dat") -eq 'changed' -and
            (Get-FileHash "$target\主程序.exe").Hash -eq $originalHash) "version handling for $candidate"
        Write-Output "PASS $originalVersion -> $candidate returned $expected"
    }
    Write-Output 'PASS installation, Unicode, launch, shortcuts, HKCU, repair and update'
    $record = Join-Path $target '.sq-install.json'
    $original = [IO.File]::ReadAllBytes($record)
    [IO.File]::AppendAllText($record, ' ')
    Invoke-TestApp $remove '--silent' 5
    Assert-Result (Test-Path "$target\主程序.exe") 'modified receipt blocks removal'
    [IO.File]::WriteAllBytes($record, $original)
    Invoke-TestApp $remove '--silent'
    Assert-Result (!(Test-Path $remove) -and !(Test-Path $link) -and !(Test-Path $key)) 'self removal and integration cleanup'
    Assert-Result ((Test-Path "$target\用户.ini") -and (Test-Path "$target\资源\空.dat") -and
        !(Test-Path "$target\资源\原始.bin")) 'preserved data'
    Invoke-TestApp $setup '--silent'
    $default = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) "Programs\$id"
    Assert-Result (Test-Path "$default\主程序.exe") 'default location'
    Invoke-TestApp "$default\Uninstall.exe" '--silent'
    Assert-Result (!(Test-Path $default) -and !(Test-Path $key)) 'empty folder cleanup'
    Write-Output 'PASS silent uninstall, user data preservation, default current-user path'
} finally {
    if (Test-Path $key) {
        $installed = (Get-ItemProperty $key).InstallLocation
        Write-Warning "Test installation remains at $installed"
    }
}
$absolute = (Resolve-Path -LiteralPath $work).Path
if ((Split-Path $absolute -Parent) -eq $bin -and (Split-Path $absolute -Leaf) -eq $id) {
    Remove-Item -LiteralPath $absolute -Recurse -Force
}
