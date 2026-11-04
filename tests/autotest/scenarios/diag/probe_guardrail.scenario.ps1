# A road guardrail on Harbor (guardrail_10 at 2155.7 2962.1): what rays across it
# meet at a crouching body's heights; and stairs, bridges, fences about the
# warehouses (what else may be "railings").
@{
    Name = "diag-probe-guardrail"
    Tags = @("diag", "companion")
    SummaryRu = "Диагностика: отбойник (guardrail) на Harbor - что встречают лучи на высотах тела"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $false }
    Body = {
        Step "rays across the guardrail" {
            Send-Game host "coop_god 1"
            Pause-Game 4
            $m = New-Mark
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2150,y=2962,z=103},{x=0,y=0,z=0})'
            Pause-Game 4
            Send-Game host "coop_test_findobj 2155.7 2962.1 102 3 guardrail"
            $g = 101.8
            foreach ($h in @(0.2, 0.4, 0.55, 0.7, 0.85, 1.0, 1.2)) {
                $z = [math]::Round($g + $h, 2)
                Send-Game host ("coop_test_rays 2152.7 2962.1 $z 2158.7 2962.1 $z")
                Send-Game host ("coop_test_rays 2155.7 2959.1 $z 2155.7 2965.1 $z")
            }
            Send-Game host "coop_test_rays 2155.7 2962.1 106 2155.7 2962.1 100"
            Send-Game host "coop_test_rays 2155.2 2962.1 106 2155.2 2962.1 100"
            Send-Game host "coop_test_rays 2156.2 2962.1 106 2156.2 2962.1 100"
            Send-Game host "coop_test_rays 2155.7 2961.6 106 2155.7 2961.6 100"
            Send-Game host "coop_test_rays 2155.7 2962.6 106 2155.7 2962.6 100"
            Pause-Game 2
            foreach ($p in @(@(2380, 3000, 103), @(2101, 2975, 106), @(2250, 2950, 103))) {
                foreach ($f in @("stair", "bridge", "fence", "balcon", "ladder", "barrier")) {
                    Send-Game host ("coop_test_findobj " + $p[0] + " " + $p[1] + " " + $p[2] + " 120 " + $f)
                }
                Pause-Game 1
            }
            Pause-Game 2
            $hits = @(Find-Log host '^\[CoopTest\] (ray hit|rays:|findobj|brush|entity)' $m -All)
            foreach ($h in $hits) { Check $true $h.Text }
            Check ($hits.Count -gt 0) "the probe logged"
        }
    }
}
