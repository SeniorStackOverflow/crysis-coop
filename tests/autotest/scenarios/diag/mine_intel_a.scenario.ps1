# 2026-11-04, the user's Mine game: the office laptop's download was done (checkpoint Mine_04
# "Downloaded the Intel" reached and saved), then nothing: the secondary objective "Infiltrate the
# office" stayed open, nobody spoke. FG_MissionFlow completes it from Mine_04's SaveDone (RandomDelay
# 1-2 s -> objective Completed -> Strickland's AB1_Strickland_Upload_done -> Hostage_location); the
# coop checkpoint node never sent SaveDone (CryAction's node sends it right after its save call).
# On a copy of his campaign at Mine_03 (saved by the old mod):
#  1. the load: Mine_03's own SaveDone (Strickland_Found_office) comes now, as the save lacks it;
#  2. the host uses the laptop (InteractiveEntity OnUsed, as the use key): 5 s download, Mine_04,
#     the objective completed (broadcast -> 1, seen in the companion's game too), a dialog;
#  3. coop_load: the new Mine_04 checkpoint (savedone=1) sends nothing again, the objective stays
#     done after the load.
# The A side (mine-intel-a: COOP_TEST_OLD_SAVEDONE=1, the old way) shows none of it.
@{
    Name = "mine-intel-a"
    Tags = @("load")
    SummaryRu = "СТАРОЕ ПОВЕДЕНИЕ (A): Mine: ноутбук в офисе (копия кампании пользователя с Mine_03) - доп. задание засчитано, Стрикленд говорит, после загрузки задание остаётся выполненным"
    Session = @{ Fixture = "save:mine1104a"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 2"); Env = @{ COOP_TEST_OLD_SAVEDONE = "1" } }
    Params = @{ Old = $true }
    Body = {
        param($P)
        $old = [bool]$P.Old
        Step "continued at Mine_03 (saved by the old mod): its SaveDone now" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_god 2"
            Pause-Game 3
            $loaded = Find-Log host '^\[CoopSave\] progress loaded: mine, checkpoint Mine_03'
            Require ($null -ne $loaded) "the campaign continued at Mine_03"
            $resend = Find-Log host '^\[CoopSave\] checkpoint Mine_03 was saved before its SaveDone reached the level'
            $sent = @(Find-Log host '^\[CoopFlow\] checkpoint Mine_03: SaveDone sent on in (\S+)' $null -All)
            $talk = @(Find-Log host '^\[CoopDialog\] line (\S+) starts' $null -All)
            Check $true ("after the load: " + $(if ($resend) { $resend.Text -replace '^\[CoopSave\] ', '' } else { 'no SaveDone sent on' }) + "; nodes: " + (($sent | ForEach-Object { $_.Match.Groups[1].Value }) -join ', ') + "; dialog lines: " + (($talk | ForEach-Object { $_.Match.Groups[1].Value }) -join ', '))
            if ($old) {
                Check ($null -eq $resend -and $sent.Count -eq 0) "old way: nothing sent on after the load"
            } else {
                Check ($null -ne $resend -and $sent.Count -eq 1) "Mine_03's SaveDone sent on after the load (once: $($sent.Count))"
                Check ($talk.Count -ge 1) "a dialog came from it ($($talk.Count) lines)"
            }
            $script:m = New-Mark
        }
        Step "the host uses the office laptop: download, Mine_04, the objective" {
            $m = $script:m
            Send-Game host '#local l=System.GetEntityByName("LaptopBig_Download1"); System.LogAlways("[CHK] laptop usable "..tostring(l and l.bUsable)); if l then l:OnUsed(System.GetEntity(g_localActorId),0) end'
            $cp = Wait-Log host '^\[CoopSave\] checkpoint Mine_04 reached' 25 $m
            Require ($null -ne $cp) "the download reached checkpoint Mine_04"
            $obj = Wait-Log host '^\[CoopObj\] broadcast Mine\.Objective_03 -> (\d)' 15 $m
            Pause-Game 6
            $done = Find-Log host '^\[CoopFlow\] checkpoint Mine_04: SaveDone' $m
            $saved = Find-Log host '^\[CoopSave\] checkpoint Mine_04 saved' $m
            $talk = @(Find-Log host '^\[CoopDialog\] line (\S+) starts' $m -All)
            $client = Find-Log companion '^\[CoopObj\] objective Mine\.Objective_03 -> status (1)' $m
            Check $true ("objective: " + $(if ($obj) { $obj.Text } else { 'no change' }) + "; SaveDone: " + [bool]$done + "; saved: " + [bool]$saved + "; dialog lines: " + (($talk | ForEach-Object { $_.Match.Groups[1].Value }) -join ', ') + "; companion's game: " + $(if ($client) { $client.Text } else { 'nothing' }))
            if ($old) {
                Check ($null -eq $obj) "old way: the objective was not completed"
            } else {
                Check ($null -ne $done) "Mine_04's SaveDone went on"
                Check ($obj -and $obj.Match.Groups[1].Value -eq '1') "the office objective completed (status 1)"
                Check ($client -and $client.Match.Groups[1].Value -eq '1') "the companion's game has it completed too"
                Check ($talk.Count -ge 1) "Strickland speaks ($($talk.Count) lines)"
            }
            $script:m2 = New-Mark
        }
        if (-not $old) {
            Step "back to the new Mine_04 checkpoint (coop_load): nothing sent again, still done" {
                $m = $script:m2
                $sv = Wait-Log host '^\[CoopSave\] checkpoint Mine_04 saved' 60 $m
                if (-not $sv) { $sv = Find-Log host '^\[CoopSave\] checkpoint Mine_04 saved' $script:m }
                Require ($null -ne $sv) "Mine_04 was saved"
                # (a dialog playing holds the save: let it end)
                Pause-Game 5
                $mL = New-Mark
                Send-Game host "coop_load"
                $ld = Wait-Log host '^\[CoopSave\] progress loaded: mine, checkpoint Mine_04' 60 $mL
                Require ($null -ne $ld) "Mine_04 loaded"
                Pause-Game 8
                $again = Find-Log host '^\[CoopSave\] checkpoint Mine_04 was saved before' $mL
                $obj = @(Find-Log host '^\[CoopObj\] broadcast Mine\.Objective_03 -> (\d)' $mL -All)
                $state = Wait-Log host '^\[CoopObjState\] active:(.*)' 70 $mL
                Check $true ("after the load: sent again: " + [bool]$again + "; objective changes: " + (($obj | ForEach-Object { $_.Match.Groups[1].Value }) -join ',') + "; " + $(if ($state) { $state.Text } else { 'no objective list' }))
                Check ($null -eq $again) "the new checkpoint sends nothing again"
                Check ($state -and $state.Match.Groups[1].Value -notmatch 'Objective_03') "the office objective is not open after the load"
            }
        }
    }
}
