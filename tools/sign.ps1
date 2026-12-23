# Authenticode 簽章。需要憑證：公司程式碼簽署憑證（.pfx 或憑證存放區 thumbprint）。
# 用法：
#   .\sign.ps1 -Pfx C:\path\cert.pfx            （會詢問 pfx 密碼）
#   .\sign.ps1 -Thumbprint <指紋>               （憑證在 CurrentUser\My）
#   .\sign.ps1 -SelfSigned                      （建立自簽憑證；需管理員把匯出的 .cer 加入信任才有效）
param(
  [string]$Exe = (Join-Path $PSScriptRoot '..\build\CardDavTool_x64.exe'),
  [string]$Pfx, [string]$Thumbprint, [switch]$SelfSigned,
  [string]$TimestampUrl   # 可選：RFC3161 時間戳記伺服器；會連外，內網請留空
)
$ErrorActionPreference = 'Stop'
if ($SelfSigned) {
  $cert = New-SelfSignedCertificate -Type CodeSigningCert -Subject 'CN=CardDAV Tool' -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(3)
  $cer = Join-Path (Split-Path $Exe) 'CardDavTool-signing.cer'
  Export-Certificate -Cert $cert -FilePath $cer | Out-Null
  Write-Host "已匯出公開憑證（交給 ApexOne/AD 管理員信任）：$cer"
} elseif ($Pfx) {
  $cert = Get-PfxCertificate -FilePath $Pfx
} elseif ($Thumbprint) {
  $cert = Get-Item "Cert:\CurrentUser\My\$Thumbprint"
} else { throw '請指定 -Pfx、-Thumbprint 或 -SelfSigned' }
$args = @{ FilePath = $Exe; Certificate = $cert; HashAlgorithm = 'SHA256' }
if ($TimestampUrl) { $args.TimestampServer = $TimestampUrl }
$r = Set-AuthenticodeSignature @args
$r | Format-List Status, StatusMessage, SignerCertificate
(Get-FileHash $Exe -Algorithm SHA256).Hash
