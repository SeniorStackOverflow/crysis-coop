# The companion at the gun of the host's tank (see companion-crew-tank): the host
# gets out, in the rail tunnel 200 m under the terrain: it stays at the gun as the
# story's soldier did, and nothing takes the tunnel for "under the world". He goes
# down by the tank: it gets out, down to him, revives him; back in the tank it goes
# back to the gun, the soldier still hidden.
@{
    Name = "companion-crew-tank-hostout"
    Tags = @("companion", "vehicle", "revive")
    SummaryRu = "Хост вышел из танка: компаньон остаётся за пулемётом; хост упал рядом: выходит, поднимает, потом снова садится за пулемёт; в туннеле не считает себя провалившимся"
    Session = @{ Fixture = "new:tank"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Crew = "AB1_player_start_tank_gunner"; Board = 180 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "the companion at the gun" {
            Require ($null -ne (Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') $P.Board)) "the companion is at the gun"
            Pause-Game 5
        }
        Step "the host gets out: it stays at the gun" {
            $m = New-Mark
            Send-Game host "coop_test_enter out"
            Require ($null -ne (Wait-Log host 'Nomad left vehicle' 20 $m)) "the host is out"
            Pause-Game 10
            Check ((Count-Log host 'Companion left vehicle' $m) -eq 0) "it stayed at the gun with the host near"
        }
        Step "the host down by the tank: it gets out and revives him" {
            $m = New-Mark
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 1
            Send-Game host "coop_god 1"
            $out = Wait-Log host 'Companion left vehicle' 20 $m
            Check ($null -ne $out) "it got out for him"
            $up = Wait-Log host 'revived Nomad|Nomad is up again' 60 $m
            Check ($null -ne $up) "it revived him"
            Check ((Count-Log companion 'out of the world' $m) -eq 0) "on foot in the tunnel, under 200 m of terrain: not 'out of the world'"
        }
        Step "the host back in the tank: it goes back to the gun" {
            Pause-Game 3
            $m = New-Mark
            Send-Game host "coop_test_enter $v 1"
            Require ($null -ne (Wait-Log host "Nomad entered vehicle $v" 20 $m)) "the host is back in"
            $in = Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') 30 $m
            Check ($null -ne $in) "it went back to the gun"
            $mH = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Crew + '"); System.LogAlways("[CHK] the soldier hidden "..tostring(e and e:IsHidden()))')
            $h = Wait-Log host '^\[CHK\] the soldier hidden (\S+)' 10 $mH
            Check ($h -and $h.Match.Groups[1].Value -eq 'true') ($(if ($h) { $h.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
    }
}
