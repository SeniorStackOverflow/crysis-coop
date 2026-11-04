# A bar fence (metalfence_b_16m, the sections along x 2199 from y 2948.8) and
# the first warehouse's stairs (warehouse_stairs*.cgf at 2286.1 2987.3): what rays
# across them meet at a body's heights.
@{
    Name = "diag-probe-barfence"
    Tags = @("diag", "companion")
    SummaryRu = "Диагностика: решётчатый забор (metalfence_b) и лестница склада - что встречают лучи"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $false }
    Body = {
        Step "rays across the bar fence and the stairs" {
            Send-Game host "coop_god 1"
            Pause-Game 4
            $m = New-Mark
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2195,y=2972,z=103},{x=0,y=0,z=0})'
            Pause-Game 4
            Send-Game host "coop_test_findobj 2199 2972 102 9 metalfence"
            foreach ($y in @(2956.3, 2972.1, 2972.4)) {
                foreach ($h in @(0.1, 0.3, 0.6, 0.9, 1.2, 1.5, 1.8, 2.1)) {
                    $z = [math]::Round(102.0 + $h, 2)
                    Send-Game host ("coop_test_rays 2196 $y $z 2202 $y $z")
                }
                Send-Game host ("coop_test_rays 2193 $y 103.6 2205 $y 102.4")
            }
            Pause-Game 2
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2282,y=2984,z=103.5},{x=0,y=0,z=0})'
            Pause-Game 4
            Send-Game host "coop_test_findobj 2286 2987 103 14 stairs"
            Send-Game host "coop_test_findobj 2286 2987 103 14 rail"
            foreach ($x in @(2280, 2284, 2288, 2292)) {
                Send-Game host ("coop_test_rays $x 2987.3 112 $x 2987.3 100")
                Send-Game host ("coop_test_rays $x 2980 104 $x 2995 104")
                Send-Game host ("coop_test_rays $x 2980 105.5 $x 2995 105.5")
            }
            Pause-Game 2
            $hits = @(Find-Log host '^\[CoopTest\] (ray hit|rays:|findobj|brush|entity)' $m -All)
            foreach ($h in $hits) { Check $true $h.Text }
            Check ($hits.Count -gt 0) "the probe logged"
        }
    }
}
