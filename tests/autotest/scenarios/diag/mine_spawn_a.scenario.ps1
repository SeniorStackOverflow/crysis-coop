# The user's game of 2026-11-03: Tank ended, on to Mine (Awakening) with the companion; the host found
# himself outside the map, the punishing area took his health, he fell and died, back to the checkpoint;
# the second time it went well. Mine has no SpawnPoint: the host's first revive ("no leader/anchor for
# Nomad, SP-style spawn at origin") put him at the world's origin. Mostly it comes while the level loads
# and the level's start moves him on; the first time it came after the start (after "checkpoint
# mine_start reached") and threw him from the camp to the origin. Here: the same level change with the
# companion (the start as it comes), then that late first revive on purpose. Expected: the host stays
# where the level's start put him. The A side (mine-spawn-a, coop_test_old_spawn 1) runs the old rule.
@{
    Name = "mine-spawn-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: Переход Tank -> Mine (Пробуждение) с компаньоном, как в игре 03.11: хост на месте старта уровня, поздний первый спавн его не выкидывает за карту"
    Session = @{ Fixture = "save:tank1102b"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Cvars = @{ coop_test_old_spawn = 1 } }
    Params = @{ Camp = @(2159.0, 2338.0); LoadWithin = 300 }
    Body = {
        param($P)
        $where = '#local h=System.GetEntity(g_localActorId); local p=h:GetWorldPos(); System.LogAlways(string.format("[CHK] TAG: host at %.1f %.1f %.1f, the terrain %.1f, hp %d", p.x, p.y, p.z, System.GetTerrainElevation(p), h.actor:GetHealth()))'
        function Get-At($Tag, $Since) {
            $l = Wait-Log host ('^\[CHK\] ' + [regex]::Escape($Tag) + ': host at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+), the terrain (-?[\d.]+), hp (-?\d+)') 10 $Since
            if (-not $l) { return $null }
            $g = $l.Match.Groups
            [pscustomobject]@{ X = [double]$g[1].Value; Y = [double]$g[2].Value; Z = [double]$g[3].Value; T = [double]$g[4].Value; Hp = [int]$g[5].Value; Text = $l.Text -replace '^\[CHK\] ', '' }
        }
        function Get-Off($a, $c) { [Math]::Sqrt([Math]::Pow($a.X - $c[0], 2) + [Math]::Pow($a.Y - $c[1], 2)) }
        Step "Tank with the companion, then the level ends: on to Mine" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game on Tank"
            Pause-Game 5
            $script:end = New-Mark
            Send-Game host '#g_gameRules:EndLevel({nextlevel="mine"})'
            Require ($null -ne (Wait-Log host '^\[Coop\] changing map to multiplayer/tia/coop_mine' 20 $script:end)) "Tank ended, the level changes to Mine"
        }
        Step "Mine: the host where the level's start puts him" {
            $rev = Wait-Log host '^\[Coop\] revived Nomad$' $P.LoadWithin $script:end
            Require ($null -ne $rev) "the host revived in Mine"
            $first = Find-Log host '^\[Coop\] (no leader/anchor for Nomad.*|host stays where.*|host starts at .*)' $script:end
            Check $true ("the host's first revive: " + $(if ($first) { $first.Text -replace '^\[Coop\] ', '' } else { 'no line' }))
            Require ($null -ne (Wait-Log host 'revived Companion' 240 $script:end)) "the companion came along to Mine"
            Send-Game host "coop_god 1"
            Pause-Game 10
            $m = New-Mark
            Send-Game host $where.Replace("TAG", "after the start")
            $a = Get-At "after the start" $m
            Require ($null -ne $a) "the host's place logged"
            Check ((Get-Off $a $P.Camp) -lt 60 -and $a.Z -gt $a.T - 2.0) ("the host by the camp where Mine starts: " + $a.Text)
            $pun = Count-Log host 'type=punish' $script:end
            Check ($pun -eq 0) "no hits of the area outside the map since the level change ($pun)"
            $script:start = $a
        }
        # (the world not ready yet at that moment, as in the user's game: no leader, no anchor to spawn by)
        Step "the host's first revive comes late, after the start (as the first time in the user's game)" {
            $m = New-Mark
            Send-Game host '#local wr=g_gameRules.coopWorldReady; g_gameRules.coopWorldReady=false; g_gameRules.coopHostSpawned=false; g_gameRules:RevivePlayer(g_localActor.actor:GetChannel(), g_localActor); g_gameRules.coopWorldReady=wr; System.LogAlways("[CHK] a late first revive")'
            Require ($null -ne (Wait-Log host '^\[CHK\] a late first revive' 10 $m)) "the late revive ran"
            $line = Find-Log host '^\[Coop\] (no leader/anchor for Nomad.*|host stays where.*|host starts at .*)' $m
            Check $true ("what it did: " + $(if ($line) { $line.Text -replace '^\[Coop\] ', '' } else { 'no line' }))
            Pause-Game 4
            $m2 = New-Mark
            Send-Game host $where.Replace("TAG", "after the late revive")
            $b = Get-At "after the late revive" $m2
            Require ($null -ne $b) "the host's place logged"
            $moved = [Math]::Sqrt([Math]::Pow($b.X - $script:start.X, 2) + [Math]::Pow($b.Y - $script:start.Y, 2))
            Check ($moved -lt 5.0 -and $b.Z -gt $b.T - 2.0) ("the host stays where he was ({0:N1} m from it): {1}" -f $moved, $b.Text)
            Check ((Count-Log host 'type=punish' $m) -eq 0) "no hits of the area outside the map after it"
        }
    }
}
