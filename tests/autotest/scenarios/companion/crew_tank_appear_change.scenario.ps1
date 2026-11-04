# The user's game of 2026-10-26, as it came: Harbor ended with the companion in the
# game, it came along to Onslaught (no new connection) and "for a moment appeared,
# then vanished, then appeared": the server gave it a tank of its own (spawned an
# extra US_tank, seat driver, it got out at once, the fall through the tunnel floor
# after). Here the same way in: a level end on Harbor. The host's game writes down
# every change in what it sees of the other player from the moment its own tank
# is there. Expected before: on foot, in US_tank_coop_1, on foot again, and hundreds
# of metres of fall: FAIL. Fixed: it goes to the host's gun and stays: PASS.
@{
    Name = "companion-crew-tank-appear-change"
    Tags = @("companion", "vehicle", "regress")
    SummaryRu = "Harbor -> Натиск с компаньоном (игра 26.10): компаньон не мелькает (появился-пропал-появился), своего танка нет, садится за пулемёт танка хоста"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Crew = "AB1_player_start_tank_gunner"; LoadWithin = 240; Board = 180; After = 25; FloorZ = 266.6 }
    Body = {
        param($P)
        $ready = (Get-Boot).Marks.Ready
        Step "Harbor with the companion, then the level ends: on to Onslaught" {
            Send-Game host "coop_god 1"
            Require ($null -ne (Wait-Log host 'renamed to (\$\d)?Companion|revived Companion' 240 $ready)) "the companion came into the game on Harbor"
            Pause-Game 5
            $script:end = New-Mark
            Send-Game host '#g_gameRules:EndLevel({nextlevel="tank"})'
            Require ($null -ne (Wait-Log host '^\[Coop\] changing map to multiplayer/tia/coop_tank' 20 $script:end)) "Harbor ended, the level changes to Onslaught"
        }
        Step "the host in his tank: from here on all it sees of the other player" {
            Require ($null -ne (Wait-Log host ('Nomad entered vehicle ' + $P.Vehicle) $P.LoadWithin $script:end)) "the host is in his tank"
            $script:seen = Start-SeeWatch
        }
        Step "it takes the gun, and stays" {
            $in = Wait-Log host ('Companion entered vehicle ' + $P.Vehicle + ' seat gunner') $P.Board $script:end
            Check ($null -ne $in) "the companion took the gunner's seat of the host's tank"
            Pause-Game $P.After
            Stop-SeeWatch
            Pause-Game 1
            $w = Get-SeePath $script:seen
            Check $true ("what the host's game saw: " + $w.Path)
            Check ($w.Count -ge 1) "the watch ran"
            Check ($w.Blinks -eq 0) ("no appearing again after it had gone: {0} times" -f $w.Blinks)
            Check ($w.Own -eq 0) ("never in a vehicle of its own: {0} times" -f $w.Own)
            Check ($w.LowestZ -ge ($P.FloorZ - 5)) ("no fall: lowest z {0:N1} (the tunnel's floor {1})" -f $w.LowestZ, $P.FloorZ)
            Check ((Count-Log host 'spawned an extra .* for Companion' $script:end) -eq 0) "no tank of its own"
            Check ((Count-Log host 'Companion gets out of' $script:end) -eq 0) "it never got out of anything"
            Check ((Count-Log host 'Companion left vehicle' $script:end) -eq 0) "still at the gun"
            Check ((Count-Log companion 'out of the world' $script:end) -eq 0) "never out of the world"
        }
    }
}
