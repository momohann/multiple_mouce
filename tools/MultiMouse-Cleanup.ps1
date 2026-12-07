# MultiMouse クリーンアップ (アンインストール後の後片付け)
#
# MultiMouse を削除した後も残っているものを取り除き、Windows のマウスの設定を
# 元に戻します。MultiMouse.exe がなくても動きます。
#
#  1. 実行中の MultiMouse を終了する (自動起動で起動した古いコピーを含む)
#  2. 補助サービス「MultiMouse ロック画面ポインタ」と C:\Program Files\MultiMouse を削除する (管理者の確認あり)
#     セットアップでインストールした場合は「アプリと機能」の登録とショートカットも削除する
#  3. Windows のポインター (カーソル) とマウスの設定を元に戻す
#  4. 自動起動の登録と復元用の記録 (HKCU\Software\MultiMouse) を削除する
#  5. (確認のうえ) 設定ファイルとログを削除する
#
# 使い方: 同じフォルダの MultiMouse-Cleanup.bat をダブルクリックします。

param(
    [switch]$AdminPart,
    [switch]$RemoveSettings,
    [switch]$Quiet
)

$ErrorActionPreference = 'Continue'
$serviceName = 'MultiMouseSecureDesktop'
$installDir = Join-Path $env:ProgramFiles 'MultiMouse'
$userInstallDir = Join-Path $env:LOCALAPPDATA 'Programs\MultiMouse'
$uninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\MultiMouse'

function Step([string]$text) { Write-Host ''; Write-Host "■ $text" -ForegroundColor Cyan }
function Ok([string]$text) { Write-Host "  OK: $text" -ForegroundColor Green }
function Note([string]$text) { Write-Host "  $text" }
function Warn([string]$text) { Write-Host "  注意: $text" -ForegroundColor Yellow }

# ------------------------------------------------------------------ 管理者の作業
if ($AdminPart) {
    Step '補助サービスを停止・削除しています'
    $svc = Get-Service -Name $serviceName -ErrorAction SilentlyContinue
    if ($svc) {
        if ($svc.Status -ne 'Stopped') {
            Stop-Service -Name $serviceName -Force -ErrorAction SilentlyContinue
            try { $svc.WaitForStatus('Stopped', [TimeSpan]::FromSeconds(15)) } catch {}
        }
        & sc.exe delete $serviceName | Out-Null
        Ok 'サービスを削除しました'
    } else {
        Note 'サービスはありません'
    }
    # サービスが起動した表示用プロセス (SYSTEM) などの残り
    Get-Process -Name 'MultiMouse' -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    Start-Sleep -Milliseconds 800

    Step "$installDir を削除しています"
    if (Test-Path -LiteralPath $installDir) {
        Remove-Item -LiteralPath $installDir -Recurse -Force -ErrorAction SilentlyContinue
        if (Test-Path -LiteralPath $installDir) {
            Warn '一部のファイルを削除できませんでした。再起動後にもう一度このツールを実行してください。'
        } else {
            Ok '削除しました'
        }
    } else {
        Note 'フォルダはありません'
    }

    Step 'すべてのユーザー用のインストールの登録とショートカットを削除しています'
    if (Test-Path "HKLM:\$uninstallKey") {
        Remove-Item -Path "HKLM:\$uninstallKey" -Recurse -Force -ErrorAction SilentlyContinue
        Ok '「アプリと機能」の登録を削除しました'
    }
    $commonLinks = @(
        (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'MultiMouse.lnk'),
        (Join-Path ([Environment]::GetFolderPath('CommonPrograms')) 'MultiMouse Help.lnk'),
        (Join-Path ([Environment]::GetFolderPath('CommonDesktopDirectory')) 'MultiMouse.lnk')
    )
    foreach ($l in $commonLinks) {
        if (Test-Path -LiteralPath $l) { Remove-Item -LiteralPath $l -Force -ErrorAction SilentlyContinue; Ok "削除しました ($l)" }
    }
    exit 0
}

# ------------------------------------------------------------------ 利用者の作業
Write-Host 'MultiMouse クリーンアップ' -ForegroundColor White
Write-Host 'MultiMouse が残したものを削除し、Windows のマウスの設定を元に戻します。'

Step '実行中の MultiMouse を終了しています'
$procs = @(Get-Process -Name 'MultiMouse' -ErrorAction SilentlyContinue)
if ($procs.Count -gt 0) {
    foreach ($p in $procs) {
        try { Stop-Process -Id $p.Id -Force -ErrorAction Stop; Ok "終了しました (PID $($p.Id))" }
        catch { Note "PID $($p.Id) は管理者の作業で終了します" }
    }
    Start-Sleep -Milliseconds 500
} else {
    Note '実行中のものはありません'
}

$needAdmin = (Get-Service -Name $serviceName -ErrorAction SilentlyContinue) -or
             (Test-Path -LiteralPath $installDir) -or
             (Test-Path "HKLM:\$uninstallKey") -or
             (@(Get-Process -Name 'MultiMouse' -ErrorAction SilentlyContinue).Count -gt 0)
if ($needAdmin) {
    Step '管理者の作業を実行します (ユーザー アカウント制御の確認が表示されます)'
    try {
        $psArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", '-AdminPart')
        $p = Start-Process -FilePath 'powershell.exe' -ArgumentList $psArgs -Verb RunAs -Wait -PassThru
        if ($p.ExitCode -eq 0) { Ok '完了しました' } else { Warn "終了コード $($p.ExitCode)" }
    } catch {
        Warn '管理者の確認が取り消されたため、補助サービスと Program Files のフォルダは残っています。'
    }
}

Step 'Windows のポインターとマウスの設定を元に戻しています'
Add-Type -Namespace MultiMouseCleanup -Name Native -MemberDefinition @'
[DllImport("user32.dll", SetLastError = true)]
public static extern bool SystemParametersInfo(uint action, uint uiParam, System.IntPtr pvParam, uint winIni);
'@
$SPI_SETCURSORS = 0x0057
$SPIF_SENDCHANGE = 0x0002
# ポインター (カーソル) を、Windows で選んでいる配色から読み込み直す
[void][MultiMouseCleanup.Native]::SystemParametersInfo($SPI_SETCURSORS, 0, [IntPtr]::Zero, $SPIF_SENDCHANGE)
Ok 'ポインターを読み込み直しました'

# MultiMouse が一時的に変えた設定 (復元用の記録) を元に戻す
$restoreKey = 'HKCU:\Software\MultiMouse\Restore'
if (Test-Path $restoreKey) {
    $r = Get-ItemProperty -Path $restoreKey
    $map = @(
        @{ Name = 'DoubleClickTime';  Action = 0x0020; ByUi = $true;  Text = 'ダブルクリックの速度' },
        @{ Name = 'WheelScrollLines'; Action = 0x0069; ByUi = $true;  Text = 'ホイールのスクロール量' },
        @{ Name = 'Trails';           Action = 0x005D; ByUi = $true;  Text = 'ポインターの軌跡' },
        @{ Name = 'ClickLock';        Action = 0x101F; ByUi = $false; Text = 'クリックロック' },
        @{ Name = 'Sonar';            Action = 0x101D; ByUi = $false; Text = 'Ctrl キーでポインターの位置を表示' },
        @{ Name = 'Vanish';           Action = 0x1021; ByUi = $false; Text = '文字の入力中にポインターを非表示にする' }
    )
    foreach ($m in $map) {
        $v = $r.($m.Name)
        if ($null -eq $v) { continue }
        $v = [uint32]$v
        if ($m.ByUi) { $ok = [MultiMouseCleanup.Native]::SystemParametersInfo($m.Action, $v, [IntPtr]::Zero, $SPIF_SENDCHANGE) }
        else { $ok = [MultiMouseCleanup.Native]::SystemParametersInfo($m.Action, 0, [IntPtr][int64]$v, $SPIF_SENDCHANGE) }
        if ($ok) { Ok "$($m.Text) を元に戻しました" } else { Warn "$($m.Text) を戻せませんでした" }
    }
} else {
    Note '戻す必要のある設定の記録はありません'
}

Step '自動起動の登録を削除しています'
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$run = (Get-ItemProperty -Path $runKey -ErrorAction SilentlyContinue).MultiMouse
if ($run) {
    Remove-ItemProperty -Path $runKey -Name 'MultiMouse' -ErrorAction SilentlyContinue
    Ok "削除しました ($run)"
} else {
    Note '登録はありません'
}

Step '自分だけ用のインストールを削除しています'
$found = $false
if (Test-Path -LiteralPath $userInstallDir) {
    Remove-Item -LiteralPath $userInstallDir -Recurse -Force -ErrorAction SilentlyContinue
    if (Test-Path -LiteralPath $userInstallDir) { Warn "一部を削除できませんでした: $userInstallDir" } else { Ok "削除しました ($userInstallDir)" }
    $found = $true
}
if (Test-Path "HKCU:\$uninstallKey") {
    Remove-Item -Path "HKCU:\$uninstallKey" -Recurse -Force -ErrorAction SilentlyContinue
    Ok '「アプリと機能」の登録を削除しました'
    $found = $true
}
foreach ($l in @((Join-Path ([Environment]::GetFolderPath('Programs')) 'MultiMouse.lnk'),
                 (Join-Path ([Environment]::GetFolderPath('Programs')) 'MultiMouse Help.lnk'),
                 (Join-Path ([Environment]::GetFolderPath('Desktop')) 'MultiMouse.lnk'))) {
    if (Test-Path -LiteralPath $l) { Remove-Item -LiteralPath $l -Force -ErrorAction SilentlyContinue; Ok "削除しました ($l)"; $found = $true }
}
if (-not $found) { Note 'ありません' }

Step '復元用の記録を削除しています'
if (Test-Path 'HKCU:\Software\MultiMouse') {
    Remove-Item -Path 'HKCU:\Software\MultiMouse' -Recurse -Force -ErrorAction SilentlyContinue
    Ok '削除しました'
} else {
    Note '記録はありません'
}

$appData = Join-Path $env:APPDATA 'MultiMouse'
$localData = Join-Path $env:LOCALAPPDATA 'MultiMouse'
if ((Test-Path -LiteralPath $appData) -or (Test-Path -LiteralPath $localData)) {
    $remove = $RemoveSettings
    if (-not $remove -and -not $Quiet) {
        Write-Host ''
        $answer = Read-Host '設定ファイルとログも削除しますか？ (y = 削除する / それ以外 = 残す)'
        $remove = $answer -match '^(y|yes|はい)$'
    }
    Step '設定ファイルとログ'
    if ($remove) {
        foreach ($d in @($appData, $localData)) {
            if (Test-Path -LiteralPath $d) { Remove-Item -LiteralPath $d -Recurse -Force -ErrorAction SilentlyContinue }
        }
        Ok '削除しました'
    } else {
        Note "残しました: $appData / $localData"
    }
}

Write-Host ''
Write-Host '完了しました。' -ForegroundColor Green
Write-Host '・念のため、サインアウトするか PC を再起動してください。Windows のマウスの設定が完全に元に戻ります。'
Write-Host '・ダウンロードした MultiMouse.exe が残っていれば、削除してください。'
if (-not $Quiet) { Write-Host ''; Read-Host 'Enter キーで閉じます' | Out-Null }
