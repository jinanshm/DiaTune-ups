' diatweaks.vbs - silent (no console window) launcher for Dia Tune-ups.
' Double-click this file, or point a shortcut at it, to apply/launch/update the
' tweaks without a CMD window flashing on screen. For example, a shortcut with
' the target:  wscript.exe "C:\path\to\DiaTweaks-Windows\diatweaks.vbs" launch

Option Explicit
Dim sh, fso, root, cli, ps, pwshPath, winPsPath, cmd, args, i

Set sh = CreateObject("WScript.Shell")
Set fso = CreateObject("Scripting.FileSystemObject")
root = fso.GetParentFolderName(WScript.ScriptFullName)
cli = root & "\cli\diatweaks.ps1"

' Prefer PowerShell 7 if installed, otherwise fall back reliably to Windows PowerShell 5.1.
winPsPath = sh.ExpandEnvironmentStrings("%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe")
If fso.FileExists(winPsPath) Then
    ps = """" & winPsPath & """"
Else
    ps = "powershell.exe"
End If

pwshPath = sh.ExpandEnvironmentStrings("%ProgramFiles%\PowerShell\7\pwsh.exe")
If pwshPath <> "" Then
    If fso.FileExists(pwshPath) Then
        ps = """" & pwshPath & """"
    End If
End If

cmd = ps & " -NoLogo -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File """ & cli & """"
For i = 0 To WScript.Arguments.Count - 1
    args = Replace(WScript.Arguments(i), """", """""")
    cmd = cmd & " """ & args & """"
Next

' Window style 0 = hidden, False = do not wait for completion.
sh.Run cmd, 0, False
