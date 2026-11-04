# 2026-11-04: the user's campaign as he left it, at Mine_04 "Downloaded the Intel", saved by the old
# mod (its SaveDone never sent: the office objective open, Strickland silent). Continued with the
# fix, Mine_04's SaveDone is sent on after the load (the save does not have what it starts): the
# objective is completed, Strickland speaks. The A side (mine-intel-resume-a, COOP_TEST_OLD_SAVEDONE=1):
# the objective stays open.
@{
    Name = "mine-intel-resume-a"
    Tags = @("load")
    SummaryRu = "СТАРОЕ ПОВЕДЕНИЕ (A): Mine: продолжение кампании пользователя с Mine_04 (старое сохранение) - доп. задание засчитывается после загрузки"
    Session = @{ Sound = 'wav'; Fixture = "save:mine1104"; Campaign = "56c79107e0d7a6ff"; Companion = $false; ReadyCommands = @("coop_god 2"); Env = @{ COOP_TEST_OLD_SAVEDONE = "1" } }
    Params = @{ Old = $true }
    Body = {
        param($P)
        $old = [bool]$P.Old
        Step "continued at Mine_04 (saved by the old mod)" {
            $loaded = Find-Log host '^\[CoopSave\] progress loaded: mine, checkpoint Mine_04'
            Require ($null -ne $loaded) "the campaign continued at Mine_04"
            $obj = Wait-Log host '^\[CoopObj\] broadcast Mine\.Objective_03 -> (\d)' 20
            Pause-Game 6
            $resend = Find-Log host '^\[CoopSave\] checkpoint Mine_04 was saved before its SaveDone reached the level'
            $talk = @(Find-Log host '^\[CoopDialog\] line (\S+) starts' $null -All)
            $state = Wait-Log host '^\[CoopObjState\] active:(.*)' 70
            Check $true ("after the load: " + $(if ($resend) { $resend.Text -replace '^\[CoopSave\] ', '' } else { 'nothing sent on' }) + "; objective: " + $(if ($obj) { $obj.Text } else { 'no change' }) + "; dialog lines: " + (($talk | ForEach-Object { $_.Match.Groups[1].Value }) -join ', ') + "; " + $(if ($state) { $state.Text } else { 'no objective list' }))
            if ($old) {
                Check ($null -eq $obj) "old way: the objective stays open"
                Check ($state -and $state.Match.Groups[1].Value -match 'Objective_03') "old way: Objective_03 still in the active list"
            } else {
                Check ($null -ne $resend) "Mine_04's SaveDone sent on after the load"
                Check ($obj -and $obj.Match.Groups[1].Value -eq '1') "the office objective completed (status 1)"
                Check ($talk.Count -ge 1) "Strickland speaks ($($talk.Count) lines)"
                Check ($state -and $state.Match.Groups[1].Value -notmatch 'Objective_03') "Objective_03 no longer active"
            }
        }
    }
}
