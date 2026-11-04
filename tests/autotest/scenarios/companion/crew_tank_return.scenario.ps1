# The companion at the gun of the host's tank (see companion-crew-tank), then turned
# off in the menu: within a minute or so the story's soldier is back at the gun, as
# the level had him, and stays there. Before, the tank had no gunner for the rest of
# the level, and every save after it neither. The vehicle's script told him to get
# out as he gave the seat up, a signal his AI, off, kept: back at the gun he got out
# at once. The host getting out and in meanwhile (his squad's order to get out): the
# same if the soldier's AI kept that too.
@{
    Name = "companion-crew-tank-return"
    Tags = @("companion", "vehicle")
    SummaryRu = "Компаньона выключили: солдат возвращается за пулемёт танка и остаётся там"
    Session = @{ Fixture = "new:tank"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Crew = "AB1_player_start_tank_gunner"; Board = 180; Back = 100; Stay = 12 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "the companion at the gun, the host out and in, then it is turned off" {
            Require ($null -ne (Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') $P.Board)) "the companion is at the gun"
            Pause-Game 5
            $mO = New-Mark
            Send-Game host "coop_test_enter out"
            Require ($null -ne (Wait-Log host 'Nomad left vehicle' 20 $mO)) "the host is out"
            Pause-Game 4
            $mI = New-Mark
            Send-Game host "coop_test_enter $v 1"
            Require ($null -ne (Wait-Log host "Nomad entered vehicle $v" 20 $mI)) "the host is back in"
            Pause-Game 3
            $script:m = New-Mark
            Send-Game host "coop_companion 0"
        }
        Step "the soldier is back at the gun and stays" {
            $line = Wait-Log host ('no companion at the gun: ' + [regex]::Escape($P.Crew) + ' back at it in ' + $v + ' \(seated\)') $P.Back $script:m
            Check ($null -ne $line) ("he came back: " + $(if ($line) { $line.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Pause-Game $P.Stay
            Check ((Count-Log host ([regex]::Escape($P.Crew) + ' left vehicle') $script:m) -eq 0) "he did not get out again"
            $mH = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Crew + '"); System.LogAlways("[CHK] the soldier hidden "..tostring(e and e:IsHidden()).." in a vehicle "..tostring(e and e.actor and e.actor:GetLinkedVehicleId() ~= nil))')
            $h = Wait-Log host '^\[CHK\] the soldier hidden (\S+) in a vehicle (\S+)' 10 $mH
            Check ($h -and $h.Match.Groups[1].Value -eq 'false' -and $h.Match.Groups[2].Value -eq 'true') ($(if ($h) { $h.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
    }
}
