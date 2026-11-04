# The second warehouse's railing (mat_metal_RayProxy along x 2380.6, y 2985.4-3009.4,
# a gap 3003.7-3007.2): its heights, the floors either side, and what stands by it.
@{
    Name = "diag-probe-rail-shape"
    Tags = @("diag", "companion")
    SummaryRu = "Диагностика: форма перил второго склада и полы по обе стороны"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $false }
    Body = {
        Step "the railing's shape" {
            Send-Game host "coop_god 1"
            Pause-Game 4
            $m = New-Mark
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2390,y=2995,z=103},{x=0,y=0,z=0})'
            Pause-Game 3
            foreach ($y in @(2990, 2995, 3000, 3008)) {
                foreach ($z in @(102.95, 103.1, 103.3, 103.5, 103.7, 103.9, 104.1, 104.3, 104.5)) {
                    Send-Game host ("coop_test_rays 2378 $y $z 2383 $y $z")
                }
                foreach ($x in @(2370, 2374, 2377, 2379, 2380, 2381, 2382, 2384, 2387, 2390)) {
                    Send-Game host ("coop_test_rays $x $y 110 $x $y 100")
                }
                Pause-Game 1
            }
            Send-Game host "coop_test_findobj 2381 2995 103 6"
            Pause-Game 2
            $hits = @(Find-Log host '^\[CoopTest\] (ray hit|rays:|cmdfile: coop_test_rays|findobj|brush|entity)' $m -All)
            foreach ($h in $hits) { Check $true $h.Text }
            Check ($hits.Count -gt 0) "the probe logged"
        }
    }
}
