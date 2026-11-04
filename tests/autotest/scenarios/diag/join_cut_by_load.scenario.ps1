# The host loads a checkpoint while the companion's level still loads (everybody down, Continue on
# another checkpoint: in the user's game of 2026-11-01 the host died 72 s after the start, a join takes
# 70-100 s on Tank): the load kicks it. The flag of its cut level load stayed up: every next connect
# was cut at once, cause=25, for as long as the host played; 0 of 18 such games in the test runs got
# back in. Now it gets back in, in the same game.
# COOP_TEST_TOD_NETSYNC=1 keeps the join slow (-devmode, 100 s): a normal join is through 3 s after its
# level began to load, and the load then finds it in the game and throws nothing out (261101-160113).
@{
    Name = "companion-join-cut-by-load"
    Tags = @("companion", "join", "load", "regress")
    SummaryRu = "Хост загрузил чекпоинт, пока компаньон грузил уровень: компаньон всё равно входит сам"
    Session = @{ Fixture = "new:tank"; Companion = "late"; ReadyCommands = @("coop_god 1"); Env = @{ COOP_TEST_TOD_NETSYNC = "1"; COOP_TEST_STALL_WAIT = "280" } }
    Params = @{ Vehicle = "AB1_player_start_tank"; Join = 400 }
    Body = {
        param($P)
        Step "a save, the companion on its way, a load while its level loads" {
            Require ($null -ne (Wait-Log host ('Nomad entered vehicle ' + $P.Vehicle) 240)) "the host is in his tank"
            Pause-Game 3
            $mS = New-Mark
            Send-Game host "coop_save"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] checkpoint manual saved' 30 $mS)) "saved"
            Pause-Game 3
            $script:m = New-Mark
            Send-Game host "coop_companion 1"
            # (300 s: a tank join can stall 45 s and try again, more than once)
            Require ($null -ne (Wait-Log companion '^\[CoopAgent\] its level loads' 300 $script:m)) "its level loads"
            Pause-Game 2
            $mL = New-Mark
            Send-Game host "coop_god 1", "coop_load"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] progress loaded' 120 $mL)) "the host loaded"
            $out = Wait-Log companion '^\[CoopAgent\] out of the host''s game' 60 $mL
            Check ($null -ne $out) "the load threw it out while it joined"
            Check ((Count-Log companion '^\[CoopAgent\] its level loaded' $script:m) -le 1) "no more than that one load begun"
        }
        Step "it gets back in, in the same game" {
            $j = Wait-Log host 'renamed to (\$\d)?Companion' $P.Join $script:m
            Check ($null -ne $j) ("it came into the game: " + $(if ($j) { "yes" } else { "no, in $($P.Join) s" }))
            Check ((Count-Log host 'AI companion started' $script:m) -eq 1) ("its first game ({0} starts)" -f (Count-Log host 'AI companion started' $script:m))
            Check ((Count-Log companion 'cause=25' $script:m) -eq 0) "no connect cut by its own flag (cause=25)"
            Check ((Count-Log companion "leads to the host's game at" $script:m) -ge 1) ("relays: {0}" -f (Count-Log companion "leads to the host's game at" $script:m))
            Pause-Game 10
            Check ((Count-Log companion 'Failed ReconfigureObject' $script:m) -eq 0) "no broken stream"
        }
    }
}
