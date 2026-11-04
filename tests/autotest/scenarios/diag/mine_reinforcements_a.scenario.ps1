# The user's game of 2026-11-03 on Mine (fixture mine1103 = his checkpoint Mine_02 of 21:25:16): the camp's
# reinforcements came under the names of dead soldiers (RF_Two_2_s, RF_One_1_s, RF_Two_1_s). The companion's game
# held the bodies and the living ones under the same names; the host's AI states (who is an enemy) went to the
# bodies, and the companion took the living ones for nobody: they hit it 121 times, it shot none of them, it
# "hid" from the wrong ones in the open and died. Here: his checkpoint, the companion following, the host
# unhurt (coop_god 2), the camp's fight as it comes. Expected: it fights the RF soldiers and hits them. The A
# side (mine-reinforcements-a, COOP_TEST_OLD_NAMES=1) runs as before.
@{
    Name = "mine-reinforcements-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: Бой в лагере Mine на чекпоинте пользователя (03.11): подкрепления с именами убитых - компаньон считает их врагами, стреляет и попадает"
    Session = @{ Fixture = "save:mine1103"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 2", "coop_checkpoints 0"); Env = @{ COOP_TEST_OLD_NAMES = "1" } }
    Params = @{ Watch = 120 }
    Body = {
        param($P)
        Step "the camp after his checkpoint: the companion's game and the names" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_god 2"
            Pause-Game 2
            $mN = New-Mark
            Send-Game companion '#local t={}; for _,e in ipairs(System.GetEntitiesInSphere({x=2390,y=2295,z=235},120) or {}) do local n=e:GetName(); if e.actor and string.find(n,"^RF_") then t[n]=(t[n] or "")..string.format(" %s(%d)", e.actor:GetHealth()>0 and "alive" or "dead", e.id) end end; local s=""; for n,v in pairs(t) do s=s.." "..n..":"..v end; System.LogAlways("[CHK] RF here:"..s)'
            $n = Wait-Log companion '^\[CHK\] RF here:.*' 10 $mN
            Check $true $(if ($n) { $n.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Agent "follow" | Out-Null
        }
        Step "the fight as it comes" {
            # (from the level's start on: the camp's fight begins as the companion comes in)
            $m = (Get-Boot).Marks.Ready
            Pause-Game $P.Watch
            $fights = @(Find-Log companion '^\[CoopAgent\] fighting (RF_\S+)' $m -All)
            $hits = @(Find-Log host '^\[Coop\] HIT (RF_\S+) by Companion .*' $m -All)
            $kills = @($hits | Where-Object { $_.Text -match 'KILLED' })
            $hitBy = @(Find-Log host '^\[Coop\] DAMAGE player Companion by (RF_\S+) ' $m -All)
            $noState = @(Find-Log companion '^\[CoopAgent\] shot by RF_\S+ .* - no AI state for him here$' $m -All)
            $noEnemy = @(Find-Log companion '^\[CoopAgent\] shot by RF_\S+ .*no enemy here' $m -All)
            $twins = @(Find-Log companion '^\[CoopAI\] \d+ entities named .*' $m -All | Select-Object -First 4 | ForEach-Object { $_.Text -replace '^\[CoopAI\] ', '' })
            $hurt = @(Find-Log companion '^\[CoopAgent\] hurt \(health \d+.*' $m -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            $down = Count-Log companion '^\[CoopAgent\] you are down' $m
            Check $true ("RF soldiers it fought: " + $(if ($fights.Count) { (($fights | ForEach-Object { $_.Match.Groups[1].Value }) | Select-Object -Unique) -join ', ' } else { 'none' }))
            Check $true ("its hits on RF soldiers: {0} ({1} killed); their hits on it: {2}; down {3} times" -f $hits.Count, $kills.Count, $hitBy.Count, $down)
            Check $true ("shot by an RF soldier it had no AI state for: {0}; one it took for no enemy: {1}" -f $noState.Count, $noEnemy.Count)
            Check $true ("twins of a name: " + $(if ($twins.Count) { $twins -join ' | ' } else { 'none logged' }))
            Check $true ("its fall backs: " + $(if ($hurt.Count) { ($hurt | Select-Object -First 6) -join ' | ' } else { 'none' }))
            Require ($hitBy.Count -ge 3 -or $fights.Count -ge 1) "the RF soldiers fought it (their hits on it $($hitBy.Count))"
            Check ($fights.Count -ge 1) "it fought the RF soldiers"
            Check ($hits.Count -ge 1) "it hit the RF soldiers"
            Check ($noEnemy.Count -eq 0) "never shot by an RF soldier it took for no enemy"
        }
    }
}
