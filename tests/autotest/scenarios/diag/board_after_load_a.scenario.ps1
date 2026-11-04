# The user's game of 2026-11-02 (fixture tank1102): after a checkpoint load in the running level while he
# sat in his tank, the AI companion never got into it with him again, also not after "previous
# checkpoint". The load's revive of the host in his seat cleared his link to the tank in the companion's
# game (CActor::Revive) and the seat, still holding him, refused him again: the companion took him for a
# man on foot. Now the host who stays in his seat is not revived there, and a client links a player its
# seat holds again. The A side (board-after-load-a) runs as before.
@{
    Name = "board-after-load-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: компаньон садится в танк хоста после загрузки чекпоинта в танке и после предыдущего чекпоинта (копия кампании пользователя 02.11)"
    Session = @{ Fixture = "save:tank1102"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Env = @{ COOP_TEST_OLD_REVIVE = "1" } }
    Params = @{ Vehicle = "AB1_player_tank_asian"; Board = 120 }
    Body = {
        param($P)
        $v = $P.Vehicle
        # the host as the companion's game has him: in which vehicle
        function Get-Link([string]$Tag) {
            $m = New-Mark
            Send-Game companion ('#local n=System.GetEntityByName("Nomad"); local id=n and n.actor and n.actor:GetLinkedVehicleId(); local e=id and System.GetEntity(id); local p=n and n:GetWorldPos(); System.LogAlways("[CHK] ' + $Tag + ': Nomad in "..tostring(e and e:GetName()).." at "..(p and string.format("%.0f %.0f %.0f", p.x, p.y, p.z) or "-"))')
            $l = Wait-Log companion ('^\[CHK\] ' + [regex]::Escape($Tag) + ': Nomad in (\S+) at (.*)') 15 $m
            return $l
        }
        # (the companion's game puts him in his seat 1-3 s after the server says where he sits)
        function Wait-Link([string]$Tag, [double]$Within = 12) {
            $end = (Get-Date).AddSeconds($Within)
            $k = 0
            do {
                $l = Get-Link "$Tag ($k)"
                if ($l -and $l.Match.Groups[1].Value -eq $v) { return $l }
                $k++
                Pause-Game 2
            } while ((Get-Date) -lt $end)
            return $l
        }
        function Enter-Tank($Since) {
            $in = Find-Log host ('Nomad entered vehicle ' + $v + ' seat driver') $Since
            if (-not $in) {
                $m = New-Mark
                Send-Game host ("coop_test_enter " + $v + " 1")
                $in = Wait-Log host ('Nomad entered vehicle ' + $v) 20 $m
            }
            Require ($null -ne $in) "the host drives $v"
        }
        Step "Continue: the host in the tank, the companion gets in" {
            Enter-Tank $null
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            $b = Wait-Log host ('Companion entered vehicle ' + $v) $P.Board
            Require ($null -ne $b) "the companion got into the host's tank"
            Pause-Game 3
            $l = Wait-Link "before the load"
            Check ($l -and $l.Match.Groups[1].Value -eq $v) ("in the companion's game the host is in " + $(if ($l) { $l.Match.Groups[1].Value } else { 'no answer' }))
        }
        Step "a load with the host in his seat: he stays in it in the companion's game" {
            $m = New-Mark
            Send-Game host "coop_god 1", "coop_load"
            $done = Wait-Log host '^\[CoopSave\] progress loaded' 180 $m
            Require ($null -ne $done) "loaded"
            Check ($null -ne (Find-Log host 'friend\(s\) stay in the game through the load' $m)) "the companion stayed through the load"
            Send-Game host "coop_god 1"
            Pause-Game 6
            $l = Wait-Link "after the load"
            Check ($l -and $l.Match.Groups[1].Value -eq $v) ("after the load the host is in " + $(if ($l) { $l.Match.Groups[1].Value + ' at ' + $l.Match.Groups[2].Value } else { 'no answer' }) + " in the companion's game")
        }
        Step "the host gets out and in again: the companion gets in with him" {
            $m = New-Mark
            Send-Game host "coop_test_enter out"
            Pause-Game 6
            Send-Game host ("coop_test_enter " + $v + " 1")
            Require ($null -ne (Wait-Log host ('Nomad entered vehicle ' + $v) 20 $m)) "the host is in again"
            $b = Wait-Log host ('Companion entered vehicle ' + $v) 60 $m
            Check ($null -ne $b) "the companion got in with him"
            $far = @(Find-Log host '^\[CoopAgent\] a way for Companion: .* over (\d+) m' $m -All | Where-Object { [int]$_.Match.Groups[1].Value -gt 150 })
            Check ($far.Count -eq 0) ("no way for the companion to a place far off: " + $(if ($far.Count) { $far[0].Text } else { 'none' }))
        }
        Step "previous checkpoint (the host on foot in it): the companion gets in with him" {
            $m = New-Mark
            Send-Game host "coop_test_enter out"
            Pause-Game 3
            Send-Game host "coop_load prev"
            $l = Wait-Log host '^\[CoopSave\] progress loaded: tank, checkpoint (\S+)' 180 $m
            Require ($null -ne $l) "the previous checkpoint was loaded"
            Check ($l.Match.Groups[1].Value -eq 'Tank_06') "it is Tank_06 ($($l.Match.Groups[1].Value))"
            Send-Game host "coop_god 1"
            Pause-Game 8
            $mE = New-Mark
            Enter-Tank $mE
            $b = Wait-Log host ('Companion entered vehicle ' + $v) 90 $mE
            Check ($null -ne $b) "the companion got in with him after the previous checkpoint"
            $l2 = Wait-Link "after the previous checkpoint"
            Check ($l2 -and $l2.Match.Groups[1].Value -eq $v) ("the host is in " + $(if ($l2) { $l2.Match.Groups[1].Value } else { 'no answer' }) + " in the companion's game")
            $far = @(Find-Log host '^\[CoopAgent\] a way for Companion: .* over (\d+) m' $m -All | Where-Object { [int]$_.Match.Groups[1].Value -gt 300 })
            Check ($far.Count -eq 0) ("no way for the companion to a place far off: " + $(if ($far.Count) { $far[0].Text } else { 'none' }))
        }
    }
}
