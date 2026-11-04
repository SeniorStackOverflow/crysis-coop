# A join whose network stream breaks (the old binding again: coop_test_rebind_static 1, a tank made
# during play in the save): such a game never got back in, and the host in a game going on was told
# nothing (the user's game of 2026-11-01, 11 connects in 10 minutes). Now its game quits, the host
# starts it anew and says so; 5 starts with no way in and the host is told it cannot; a load starts
# it again; what broke it gone and it gets in. The judge's D03/D04 findings here are what the scenario
# makes: read the checks.
@{
    Name = "companion-join-broken-restart"
    Tags = @("diag")
    SummaryRu = "Диагностика: вход компаньона сломался: его игра перезапускается, хосту говорят, и он входит, когда причина ушла"
    Session = @{ Fixture = "new:tank"; Companion = "late"; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Tries = 900; Join = 500 }
    Body = {
        param($P)
        Step "a tank made during play, a save, a load with the old binding" {
            Require ($null -ne (Wait-Log host ('Nomad entered vehicle ' + $P.Vehicle) 240)) "the host is in his tank"
            Pause-Game 3
            $m = New-Mark
            Send-Game host ('#local t=System.GetEntityByName("' + $P.Vehicle + '"); local s=g_gameRules:CoopVehicleSpot(t); local v=s and System.SpawnEntity({class="US_tank",name="US_tank_other",position=s,orientation={x=0,y=1,z=0}}); System.LogAlways("[CHK] other "..tostring(v and v:GetName()))')
            $x = Wait-Log host '^\[CHK\] other (\S+)' 10 $m
            Require ($x -and $x.Match.Groups[1].Value -ne 'nil') "a tank was made"
            Pause-Game 5
            $mS = New-Mark
            Send-Game host "coop_save"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] checkpoint manual saved' 30 $mS)) "saved"
            Pause-Game 3
            $mL = New-Mark
            Send-Game host "coop_test_rebind_static 1", "coop_god 1", "coop_load"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] progress loaded' 120 $mL)) "loaded"
            $b = Find-Log host '^\[CoopAI\] saved game loaded: (\d+) armed vehicles' $mL
            Check ($b -and $b.Match.Groups[1].Value -eq '52') ("the old binding: " + $(if ($b) { $b.Text } else { "no line" }))
            Pause-Game 3
        }
        Step "its game quits at the broken stream and starts anew, 5 starts, then the host is told" {
            $script:m1 = New-Mark
            Send-Game host "coop_companion 1"
            $told = Wait-Log host '^\[CoopAgent\] told the host: AI companion cannot join: its game started 5 times' $P.Tries $script:m1
            Check ($null -ne $told) ("the host is told it cannot: " + $(if ($told) { $told.Text } else { "no, in $($P.Tries) s" }))
            $st = Count-Log host 'AI companion started' $script:m1
            $en = Count-Log host "the AI companion's game ended" $script:m1
            $again = Count-Log host '^\[CoopAgent\] the host is told: AI companion could not get in' $script:m1
            Check ($st -eq 5) "its game started $st times"
            Check ($en -ge 5) "its game ended $en times"
            Check ($again -eq 4) "the host is told after each of the first four: $again times"
            Check ((Count-Log companion "the network's stream broke while it joined") -ge 1) "its last game says why"
            Check ((Count-Log host 'renamed to (\$\d)?Companion' $script:m1) -eq 0) "none of them got in"
            Pause-Game 20
            Check ((Count-Log host 'AI companion started' $script:m1) -eq 5) "no 6th start"
        }
        Step "a load counts its starts anew: it starts by itself" {
            # (the tank stays bound as static after this load too: the old binding is only undone with
            # the tank itself, 261101-095615; a game on the new binding never has it)
            $m = New-Mark
            Send-Game host "coop_test_rebind_static 0", "coop_god 1", "coop_load"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] progress loaded' 120 $m)) "loaded"
            Check ($null -ne (Wait-Log host 'AI companion started' 30 $m)) "its game started again with no word from the host"
        }
        Step "what broke it gone (the tank taken away): it gets in by itself" {
            $m = New-Mark
            Send-Game host '#local v=System.GetEntityByName("US_tank_other"); System.LogAlways("[CHK] removed "..tostring(v~=nil)); if v then System.RemoveEntity(v.id) end'
            $x = Wait-Log host '^\[CHK\] removed (\S+)' 10 $m
            Require ($x -and $x.Match.Groups[1].Value -eq 'true') "the tank was there to take away"
            $j = Wait-Log host 'renamed to (\$\d)?Companion' $P.Join $m
            Check ($null -ne $j) ("it came into the game: " + $(if ($j) { "yes" } else { "no, in $($P.Join) s" }))
            $mI = New-Mark
            Pause-Game 20
            Check ((Count-Log host "the AI companion's game ended" $mI) -eq 0) "it stays in"
        }
    }
}
