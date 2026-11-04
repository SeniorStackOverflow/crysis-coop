# The user's game of 2026-11-02 (fixture tank1102): dialogs were cut off, some never played. Tank's radio
# talk takes "the player" as its speaker; on the server that was the player closest to the dialogs'
# trigger at the level's start, often the companion behind. A line then played at him, far off, and a
# companion going down ended the dialog at once (an actor with no health). Now the host speaks them, a
# living player while the host is down. Here the host stands 300 m further from the dialogs' trigger than
# the companion: who speaks the 62 dialogs (coop_test_dialogs), the host down, then a dialog played
# (Tank.AB2_earthquake through its graph) with the host going down in it (a downed player's dialog went on
# in single player's sense: CryAction ended it). The A side
# (dialog-speaker-a) runs as before.
@{
    Name = "dialog-speaker-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: радиодиалоги Tank говорит хост, а не компаньон позади; хост ранен - живой игрок; компаньон упал во время диалога - диалог не обрывается (копия кампании пользователя 02.11)"
    Session = @{ Fixture = "save:tank1102"; Campaign = "56c79107e0d7a6ff"; Companion = $true; Sound = "wav"; ReadyCommands = @("coop_god 1"); Env = @{ COOP_TEST_OLD_DIALOG = "1" } }
    Params = @{ Graph = "DialogMission"; Node = "2364"; Port = "out" }
    Body = {
        param($P)
        $where = '#local t=System.GetEntityByName("DialogMission"):GetWorldPos(); local function d(n) local e=System.GetEntityByName(n); if not e then return -1 end local p=e:GetWorldPos(); return math.sqrt((p.x-t.x)^2+(p.y-t.y)^2) end; System.LogAlways(string.format("[CHK] TAG: host %.0f m, companion %.0f m from the dialogs trigger", d("Nomad"), d("Companion")))'
        function Get-Speakers([string]$Tag) {
            $m = New-Mark
            Send-Game host "coop_test_dialogs"
            $s = Wait-Log host '^\[CoopTest\] dialogs: (\d+), spoken by:(.*)' 10 $m
            Check ($null -ne $s) ("$Tag`: " + $(if ($s) { $s.Match.Groups[1].Value + ' dialogs, spoken by' + $s.Match.Groups[2].Value } else { 'no answer' }))
            return $s
        }
        Step "the companion in the game, the host further off" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            $n = Count-Log host 'dialog actor\(s\) are the host'
            Check $true "graphs whose dialog speaker is the host: $n"
            Send-Game host "coop_test_enter out"
            Pause-Game 3
            Send-Game host '#local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); p.x=p.x+300; p.z=System.GetTerrainElevation(p)+1.5; e:SetWorldPos(p)'
            Pause-Game 3
            $m = New-Mark
            Send-Game host $where.Replace("TAG", "apart")
            $w = Wait-Log host '^\[CHK\] apart: host (\d+) m, companion (\d+) m' 10 $m
            Require ($w -and [int]$w.Match.Groups[1].Value -gt [int]$w.Match.Groups[2].Value + 50) ("the companion is closer to the trigger: " + $(if ($w) { $w.Text -replace '^\[CHK\] apart: ', '' } else { 'no line' }))
            Pause-Game 2
            $s = Get-Speakers "the host further off"
            Check ($s -and $s.Match.Groups[2].Value -notmatch 'Companion') "no dialog spoken by the companion behind"
        }
        Step "the host down: a living player speaks" {
            $m = New-Mark
            Send-Game host "coop_god 0", "coop_test_kill Nomad", "coop_god 1"
            Pause-Game 2.5
            $s = Get-Speakers "the host down"
            Check ($s -and $s.Match.Groups[2].Value -notmatch 'Nomad') "no dialog spoken by the downed host"
            $r = Wait-Log host 'revived Nomad' 90 $m
            Check $true ("the host " + $(if ($r) { 'revived' } else { 'still down' }))
            if ($r) {
                Pause-Game 2
                $s2 = Get-Speakers "the host up again"
                Check ($s2 -and $s2.Match.Groups[2].Value -notmatch 'Companion') "the host speaks them again"
            }
        }
        Step "a dialog plays; its speaker, the host, goes down in it" {
            Send-Game host "coop_god 1"
            $mT = New-Mark
            Send-Game host '#System.LogAlways("[CHK] dialog token "..tostring(GameToken.GetToken("Level.Dialog.dialog_playing")))'
            $tk = Wait-Log host '^\[CHK\] dialog token (\S+)' 10 $mT
            Check $true ("the level's dialog lock before: " + $(if ($tk) { $tk.Match.Groups[1].Value } else { 'no answer' }))
            $m = New-Mark
            Send-Game host ("coop_debug_flow_time 0", ("coop_debug_flow `"" + $P.Graph + " " + $P.Node + " " + $P.Port + "`""))
            $first = Wait-Log host '^\[CoopDialog\] line (\S+) starts (.*)' 25 $m
            Check ($null -ne $first) ("a line started: " + $(if ($first) { $first.Text -replace '^\[CoopDialog\] ', '' } else { 'none' }))
            if ($first) {
                $at = $first.Match.Groups[2].Value
                $near = $at -match 'at the host' -or ($at -match '^(\d+) m' -and [int]$Matches[1] -lt 30)
                Check $near "the line is heard at the host: $at"
                Pause-Game 1.5
                $mK = New-Mark
                Send-Game host "coop_god 0", "coop_test_kill Nomad", "coop_god 1"
                Pause-Game 15
                $cut = @(Find-Log host '^\[CoopDialog\] line \S+ ends .*CUT OFF' $mK -All)
                Check ($cut.Count -eq 0) ("no line cut off: " + $(if ($cut.Count) { $cut[0].Text -replace '^\[CoopDialog\] ', '' } else { 'none' }))
                $more = Count-Log host '^\[CoopDialog\] line \S+ starts' $mK
                Check $true "lines started after the host went down: $more"
            }
            $all = @(Find-Log host '^\[CoopDialog\]' $m -All | Select-Object -First 14 | ForEach-Object { $_.Text -replace '^\[CoopDialog\] ', '' })
            Check $true ("dialog lines: " + ($all -join ' || '))
        }
    }
}
