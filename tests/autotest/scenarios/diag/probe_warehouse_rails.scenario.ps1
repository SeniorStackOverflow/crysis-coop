# Where the warehouses' shoot-through railings run (mat_metal_RayProxy, pierceability
# 11, found at 2280 2982.9 104 by diag-probe-barfence): rays across both
# warehouses (the first at 2286.1 2987.3, the user's second at 2374.4 2999.4) at
# 1.1 m over the ramp floor (102.9), and the floor's height along them.
@{
    Name = "diag-probe-warehouse-rails"
    Tags = @("diag", "companion")
    SummaryRu = "Диагностика: где у складов пробиваемые пулями перила (RayProxy)"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $false }
    Body = {
        Step "rays across the warehouses" {
            Send-Game host "coop_god 1"
            Pause-Game 4
            $m = New-Mark
            foreach ($wh in @(@(2286.1, 2987.3), @(2374.4, 2999.4))) {
                $cx = $wh[0]; $cy = $wh[1]
                Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=" + ($cx - 20) + ",y=" + ($cy - 20) + ",z=103},{x=0,y=0,z=0})")
                Pause-Game 3
                Send-Game host ("#System.LogAlways(""[CHK] warehouse " + $cx + " " + $cy + """)")
                for ($d = -16; $d -le 16; $d += 1) {
                    $x = [math]::Round($cx + $d, 1); $y = [math]::Round($cy + $d, 1)
                    Send-Game host ("coop_test_rays $x " + ($cy - 18) + " 104.0 $x " + ($cy + 18) + " 104.0")
                    Send-Game host ("coop_test_rays " + ($cx - 18) + " $y 104.0 " + ($cx + 18) + " $y 104.0")
                }
                Pause-Game 2
            }
            $hits = @(Find-Log host '^\[CoopTest\] (ray hit .*(RayProxy|pierceable|nodraw|canvas|ladder)|cmdfile: coop_test_rays)|^\[CHK\] warehouse' $m -All)
            foreach ($h in $hits) { Check $true $h.Text }
            Check ($hits.Count -gt 0) "the probe logged"
        }
    }
}
