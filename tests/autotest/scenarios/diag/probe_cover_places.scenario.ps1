# What hid the companion in the user's game of 2026-10-26 (Harbor; companion.log
# 1940-2025): it fell back to (2382,3008,104) in the second warehouse and was
# shot there ~30 times from 5-10 m by Second_Warehouse_1 at (2372,3005,103),
# its own shots held "something in the way" 83 frames. Each ray here lists
# every hit: the surface, its pierceability (a bullet's is 7: it flies through
# surfaces above that), what the bot's eyes make of it, the model. Also the
# hut roof the host stood on in the forest village (1951,2955,105).
@{
    Name = "diag-probe-cover-places"
    Tags = @("diag", "companion")
    SummaryRu = "Диагностика: что между солдатом и укрытием компаньона у склада (перила?) и что за крыша в лесной деревне"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $false }
    Body = {
        Step "rays at the warehouse and the hut roof" {
            Send-Game host "coop_god 1"
            Pause-Game 4
            $m = New-Mark
            # (the host there: the level's physics about him for sure)
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2378,y=3016,z=103},{x=0,y=0,z=0})'
            Pause-Game 4
            # soldier's eyes -> its crouching head, its chest; its eyes -> his chest
            Send-Game host "coop_test_rays 2372 3005 104.7 2382 3008 105.0"
            Send-Game host "coop_test_rays 2372 3005 104.7 2382 3008 104.6"
            Send-Game host "coop_test_rays 2372 3007 104.7 2382 3008 105.0"
            Send-Game host "coop_test_rays 2382 3008 105.4 2372 3006 104.2"
            # the floor under its place and what stands round it
            Send-Game host "coop_test_rays 2382 3008 107 2382 3008 99"
            Send-Game host "coop_test_findobj 2382 3008 104 5"
            Pause-Game 2
            # the hut roof: down through it, and the hut's model
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=1945,y=2957,z=102},{x=0,y=0,z=0})'
            Pause-Game 4
            Send-Game host "coop_test_rays 1951 2955 110 1951 2955 99"
            Send-Game host "coop_test_rays 1956 2956 110 1956 2956 99"
            Send-Game host "coop_test_rays 1950 2958 102.2 1956 2956 102.2"
            Send-Game host "coop_test_findobj 1953 2956 103 6"
            Pause-Game 2
            $hits = @(Find-Log host '^\[CoopTest\] (ray hit|rays:|findobj|brush|entity)' $m -All)
            foreach ($h in $hits) { Check $true $h.Text }
            Check ($hits.Count -gt 0) "the probe logged"
        }
    }
}
