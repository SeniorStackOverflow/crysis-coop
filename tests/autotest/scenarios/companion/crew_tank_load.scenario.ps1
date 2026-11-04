# The companion at the gun of the host's tank (see companion-crew-tank), a save
# with it there, a load (the players stay connected): back at the gun, the soldier
# hidden. The load writes the save's passenger id back into the seat while the
# companion is out of it: CVehicleSeat::Enter refuses him then, thinking him seated
# (FreeAbsentSeats frees such a seat now).
@{
    Name = "companion-crew-tank-load"
    Tags = @("companion", "vehicle", "load")
    SummaryRu = "Сохранение и загрузка с компаньоном за пулемётом танка: он снова за пулемётом, солдат не вернулся"
    Session = @{ Fixture = "new:tank"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Crew = "AB1_player_start_tank_gunner"; Board = 180; Back = 90 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "the companion at the gun, saved" {
            Require ($null -ne (Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') $P.Board)) "the companion is at the gun"
            Pause-Game 5
            $mS = New-Mark
            Send-Game host "coop_save"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] checkpoint manual saved' 30 $mS)) "saved"
            Pause-Game 3
        }
        Step "loaded: back at the gun" {
            $m = New-Mark
            Send-Game host "coop_god 1", "coop_load"
            $done = Wait-Log host '^\[CoopSave\] progress loaded' 120 $m
            Require ($null -ne $done) "loaded"
            $in = Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') $P.Back $m
            Check ($null -ne $in) "back at the gun after the load"
            Check ((Count-Log host 'NOT FREED' $m) -eq 0) "no seat left holding someone"
            Check ((Count-Log host 'could not get into' $m) -eq 0) "the seat took it"
            Check ((Count-Log host 'spawned an extra .* for Companion' $m) -eq 0) "no tank of its own"
            Pause-Game 3
            $mH = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Crew + '"); System.LogAlways("[CHK] the soldier hidden "..tostring(e and e:IsHidden()).." in a vehicle "..tostring(e and e.actor and e.actor:GetLinkedVehicleId()))')
            $h = Wait-Log host '^\[CHK\] the soldier hidden (\S+)' 10 $mH
            Check ($h -and $h.Match.Groups[1].Value -eq 'true') ($(if ($h) { $h.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
    }
}
