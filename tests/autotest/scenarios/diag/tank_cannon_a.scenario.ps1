# The user's game of 2026-11-02 (campaign "checking", copied as fixture tank1102: Tank_07 current, Tank_06
# previous): the main gun of AB1_player_tank_asian never fired, the coaxial gun did. Every vehicle gun of
# his saves had lost its vehicle (hostId 0) and looked for its shells in the driver's pockets. After each
# load the guns are put on their vehicles again. The A side (tank-cannon-a) runs as before.
@{
    Name = "tank-cannon-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: пушка танка после загрузки (копия кампании пользователя 02.11): главный калибр стреляет, после «Продолжить» и после предыдущего чекпоинта"
    Session = @{ Fixture = "save:tank1102"; Campaign = "56c79107e0d7a6ff"; Companion = $false; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Env = @{ COOP_TEST_NO_REMOUNT = "1" } }
    Params = @{ Vehicle = "AB1_player_tank_asian"; Shots = 3 }
    Body = {
        param($P)
        $v = $P.Vehicle
        function Enter-Tank($Since) {
            $in = Find-Log host ('Nomad entered vehicle ' + $v + ' seat driver') $Since
            if (-not $in) {
                $m = New-Mark
                Send-Game host ("coop_test_enter " + $v + " 1")
                $in = Wait-Log host ('Nomad entered vehicle ' + $v) 20 $m
            }
            Require ($null -ne $in) "the host drives $v"
        }
        function Test-Cannon([string]$Tag) {
            Pause-Game 2
            $m = New-Mark
            for ($i = 0; $i -lt $P.Shots; $i++) {
                Send-Game host "coop_test_key v_attack1 1"
                Pause-Game 0.4
                Send-Game host "coop_test_key v_attack1 0"
                Pause-Game 4.6
            }
            Pause-Game 6
            $n = Count-Log host 'EXPLOSION of Nomad: damage \d+ radius 3\.0-5\.0' $m
            Check ($n -ge 2) "$Tag`: the main gun fired: $n of $($P.Shots) shells went off"
            $m2 = New-Mark
            Send-Game host "coop_test_key v_attack2 1"
            Pause-Game 1.5
            Send-Game host "coop_test_key v_attack2 0"
            Pause-Game 1
        }
        Step "Continue: Tank_07, the host in the tank" {
            $c = Find-Log host 'continuing campaign "checking": tank, checkpoint (\S+)'
            Require ($null -ne $c) "the campaign was continued"
            Check ($c.Match.Groups[1].Value -eq 'Tank_07') "it started at Tank_07 ($($c.Match.Groups[1].Value))"
            $r = Find-Log host 'vehicle guns were not on their vehicles'
            Check $true ("after the load: " + $(if ($r) { $r.Text -replace '^\[CoopSave\] ', '' } else { 'no gun put back' }))
            Enter-Tank $null
        }
        Step "the main gun after Continue" {
            Test-Cannon "after Continue"
        }
        Step "the previous checkpoint (in the running level), the main gun again" {
            $m = New-Mark
            Send-Game host "coop_test_enter out"
            Pause-Game 3
            Send-Game host "coop_load prev"
            $l = Wait-Log host '^\[CoopSave\] progress loaded: tank, checkpoint (\S+)' 180 $m
            Require ($null -ne $l) "the previous checkpoint was loaded"
            Check ($l.Match.Groups[1].Value -eq 'Tank_06') "it is Tank_06 ($($l.Match.Groups[1].Value))"
            Check ($null -ne (Find-Log host 'no level load' $m)) "into the running level"
            Send-Game host "coop_god 1"
            $r = Find-Log host 'vehicle guns were not on their vehicles' $m
            Check $true ("after the load: " + $(if ($r) { $r.Text -replace '^\[CoopSave\] ', '' } else { 'no gun put back' }))
            Pause-Game 3
            Enter-Tank $m
            Test-Cannon "after the previous checkpoint"
        }
    }
}
