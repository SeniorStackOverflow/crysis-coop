# The soldier back at the gun (companion-crew-tank-return) only when no companion was
# in the game: told to hold somewhere, on foot, it still reports every 2 s, and the
# host's tank had no gunner for as long as that order lasted, in the saves too (the
# review). Here: at the gun; the host out and far off, it gets out; told to hold; the
# host back in. Expected before: no soldier: FAIL. Fixed: within a minute the soldier
# is back; told to play on its own again, it takes the gun back from him.
@{
    Name = "companion-crew-tank-hold"
    Tags = @("companion", "vehicle")
    SummaryRu = "Компаньону приказали стоять: за пулемёт возвращается солдат, потом компаньон снова его сменяет"
    Session = @{ Fixture = "new:tank"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Crew = "AB1_player_start_tank_gunner"; Board = 180; Back = 90; Off = 60 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "at the gun; the host out and far off: it gets out; told to hold" {
            Require ($null -ne (Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') $P.Board)) "the companion is at the gun"
            Pause-Game 5
            $mO = New-Mark
            Send-Game host "coop_test_enter out"
            Require ($null -ne (Wait-Log host 'Nomad left vehicle' 20 $mO)) "the host is out"
            Pause-Game 2
            Send-Game host ('#local v=System.GetEntityByName("' + $v + '"); local p=v:GetWorldPos(); local d=v:GetDirectionVector(1); g_gameRules.game:MovePlayer(g_localActorId,{x=p.x-d.x*' + $P.Off + ',y=p.y-d.y*' + $P.Off + ',z=p.z+1},{x=0,y=0,z=0})')
            Require ($null -ne (Wait-Log host 'Companion left vehicle' 30 $mO)) "it got out, the host far off"
            Send-Agent "hold" | Out-Null
            Pause-Game 3
            $mI = New-Mark
            Send-Game host "coop_test_enter $v 1"
            Require ($null -ne (Wait-Log host "Nomad entered vehicle $v" 20 $mI)) "the host is back in"
            $script:m = New-Mark
        }
        Step "the soldier is back at the gun" {
            $line = Wait-Log host ('no companion at the gun: ' + [regex]::Escape($P.Crew) + ' back at it in ' + $v + ' \(seated\)') $P.Back $script:m
            Check ($null -ne $line) ("he came back: " + $(if ($line) { $line.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Require ($null -ne $line) "the soldier is back"
            Pause-Game 5
            Check ((Count-Log host ([regex]::Escape($P.Crew) + ' left vehicle') $script:m) -eq 0) "he did not get out again"
        }
        Step "told to play on its own: it takes the gun back" {
            $m = New-Mark
            Send-Agent "free" | Out-Null
            Check ($null -ne (Wait-Log host ([regex]::Escape($P.Crew) + ' makes room for the companion') 30 $m)) "the soldier made room again"
            Check ($null -ne (Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') 30 $m)) "it is back at the gun"
        }
    }
}
