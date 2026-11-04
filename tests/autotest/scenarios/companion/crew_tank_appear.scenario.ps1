# As companion-crew-tank-appear-change, but a companion started on Onslaught itself
# (a friend's game comes in the same way): the host's game writes down every change
# in what it sees of it, from before it connects. Expected before: on foot, in a
# tank of its own, on foot again: FAIL. Fixed: it goes to the host's gun and stays.
@{
    Name = "companion-crew-tank-appear"
    Tags = @("companion", "vehicle", "regress")
    SummaryRu = "Натиск, компаньон подключается на уровне: не мелькает (появился-пропал-появился), своего танка нет, садится за пулемёт танка хоста"
    Session = @{ Fixture = "new:tank"; Companion = "late"; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Board = 180; After = 25; FloorZ = 266.6 }
    Body = {
        param($P)
        Step "the host in his tank, the watch on, the companion on its way" {
            Require ($null -ne (Wait-Log host ('Nomad entered vehicle ' + $P.Vehicle) 240)) "the host is in his tank"
            Pause-Game 3
            $script:seen = Start-SeeWatch
            Pause-Game 1
            $script:m = New-Mark
            Send-Game host "coop_companion 1"
            [void](Wait-Companion 240 $script:m)
        }
        Step "it takes the gun, and stays" {
            $in = Wait-Log host ('Companion entered vehicle ' + $P.Vehicle + ' seat gunner') $P.Board $script:m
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
            Check ((Count-Log host 'spawned an extra .* for Companion' $script:m) -eq 0) "no tank of its own"
            Check ((Count-Log host 'Companion gets out of' $script:m) -eq 0) "it never got out of anything"
            Check ((Count-Log host 'Companion left vehicle' $script:m) -eq 0) "still at the gun"
        }
    }
}
