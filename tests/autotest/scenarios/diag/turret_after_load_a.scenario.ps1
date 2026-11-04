# The user's game of 2026-11-02 (fixture tank1102): after "previous checkpoint" the tank's turret and gun
# were drawn turned aside as before the load, though the checkpoint had them straight. The load writes
# the saved turn into the gun parts; the drawn skeleton follows only in a skeleton update the load's own
# data cancels. Now every vehicle's skeleton is updated for the frames after a load. Here: the host
# turns the turret of AB1_player_tank_asian far aside, gets out, loads Tank_06 (the tank straight in it);
# the drawn turret must be the loaded one. The A side (turret-after-load-a) runs as before.
@{
    Name = "turret-after-load-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: башня и ствол танка после предыдущего чекпоинта стоят как в чекпоинте, а не повёрнуты, как до загрузки (копия кампании пользователя 02.11)"
    Session = @{ Fixture = "save:tank1102"; Campaign = "56c79107e0d7a6ff"; Companion = $false; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Env = @{ COOP_TEST_NO_SKELREFRESH = "1" } }
    Params = @{ Vehicle = "AB1_player_tank_asian"; Turn = 25; Near = 4 }
    Body = {
        param($P)
        $v = $P.Vehicle
        # the gun parts: logical (local) and drawn (the skeleton's joint)
        function Get-Parts([string]$Tag) {
            $m = New-Mark
            Send-Game host ("coop_test_parts " + $v)
            Pause-Game 1
            $rows = @(Find-Log host '^\[CoopTest\] part \d+ (\S+): .*local yaw (\S+) pitch (\S+), base yaw (\S+) pitch (\S+), .*drawn joint yaw (\S+) pitch (\S+), .*\(a gun.s part\)' $m -All)
            $out = @{}
            foreach ($r in $rows) {
                $g = $r.Match.Groups
                $out[$g[1].Value] = @{ Yaw = [double]::Parse($g[2].Value, [Globalization.CultureInfo]::InvariantCulture); Pitch = [double]::Parse($g[3].Value, [Globalization.CultureInfo]::InvariantCulture);
                    DrawnYaw = [double]::Parse($g[6].Value, [Globalization.CultureInfo]::InvariantCulture); DrawnPitch = [double]::Parse($g[7].Value, [Globalization.CultureInfo]::InvariantCulture) }
            }
            $text = ($out.Keys | Sort-Object | ForEach-Object { "{0} yaw {1:0} (drawn {2:0}) pitch {3:0} (drawn {4:0})" -f $_, $out[$_].Yaw, $out[$_].DrawnYaw, $out[$_].Pitch, $out[$_].DrawnPitch }) -join '; '
            Check ($out.Count -gt 0) "$Tag`: $text"
            return $out
        }
        function Angle([double]$a, [double]$b) { $d = [math]::Abs($a - $b) % 360; if ($d -gt 180) { $d = 360 - $d }; return $d }
        Step "Continue: Tank_07, the host in the tank" {
            $c = Find-Log host 'continuing campaign "checking": tank, checkpoint (\S+)'
            Require ($null -ne $c) "the campaign was continued"
            $in = Find-Log host ('Nomad entered vehicle ' + $v + ' seat driver')
            if (-not $in) {
                $m = New-Mark
                Send-Game host ("coop_test_enter " + $v + " 1")
                $in = Wait-Log host ('Nomad entered vehicle ' + $v) 20 $m
            }
            Require ($null -ne $in) "the host drives $v"
            Pause-Game 2
            $as = Get-Parts "as loaded (Continue: a level load)"
            foreach ($name in @('turret', 'cannon_base')) {
                if ($as.ContainsKey($name)) { Check ((Angle $as[$name].DrawnYaw $as[$name].Yaw) -lt $P.Near -and (Angle $as[$name].DrawnPitch $as[$name].Pitch) -lt $P.Near) "$name drawn as loaded: drawn yaw $([math]::Round($as[$name].DrawnYaw)) pitch $([math]::Round($as[$name].DrawnPitch)), in the game $([math]::Round($as[$name].Yaw)) $([math]::Round($as[$name].Pitch))" }
            }
        }
        Step "the host turns the turret aside and gets out" {
            $turned = $null
            for ($k = 0; $k -lt 16; $k++) {
                for ($i = 0; $i -lt 10; $i++) { Send-Game host "coop_test_key v_rotateyaw 8"; Pause-Game 0.1 }
                Send-Game host "coop_test_key v_rotateyaw 0"
                Pause-Game 0.5
                $parts = Get-Parts "turning ($k)"
                if ($parts.ContainsKey('turret') -and [math]::Abs($parts['turret'].Yaw) -ge $P.Turn) { $turned = $parts; break }
            }
            Require ($null -ne $turned) "the turret turned $($P.Turn) degrees or more"
            Send-Game host "coop_test_enter out"
            Pause-Game 3
            $out = Get-Parts "turned, the host out"
            Check ([math]::Abs($out['turret'].DrawnYaw) -ge $P.Turn) "drawn turned before the load: $([math]::Round($out['turret'].DrawnYaw))"
        }
        Step "previous checkpoint: the tank as in it" {
            $m = New-Mark
            Send-Game host "coop_load prev"
            $l = Wait-Log host '^\[CoopSave\] progress loaded: tank, checkpoint (\S+)' 180 $m
            Require ($null -ne $l) "the previous checkpoint was loaded"
            Check ($l.Match.Groups[1].Value -eq 'Tank_06') "it is Tank_06 ($($l.Match.Groups[1].Value))"
            Check ($null -ne (Find-Log host 'no level load' $m)) "into the running level"
            Send-Game host "coop_god 1"
            Pause-Game 3
            $after = Get-Parts "after the load"
            foreach ($name in @('turret', 'cannon_base')) {
                if (-not $after.ContainsKey($name)) { continue }
                $part = $after[$name]
                Check ((Angle $part.Yaw 0) -lt $P.Near -and (Angle $part.Pitch 0) -lt $P.Near) "$name in the game as in the checkpoint (straight): yaw $([math]::Round($part.Yaw)) pitch $([math]::Round($part.Pitch))"
                Check ((Angle $part.DrawnYaw $part.Yaw) -lt $P.Near -and (Angle $part.DrawnPitch $part.Pitch) -lt $P.Near) "$name drawn as in the game: drawn yaw $([math]::Round($part.DrawnYaw)) pitch $([math]::Round($part.DrawnPitch)), in the game $([math]::Round($part.Yaw)) $([math]::Round($part.Pitch))"
            }
            Pause-Game 10
            Get-Parts "10 s later" | Out-Null
        }
    }
}
