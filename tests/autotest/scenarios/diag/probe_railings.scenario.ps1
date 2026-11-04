# Railings on Harbor for a cover test: where they are (coop_test_findobj with
# the filter "rail") and what a ray across one meets at a crouching body's
# heights (bars, a solid proxy, its surface and pierceability).
@{
    Name = "diag-probe-railings"
    Tags = @("diag", "companion")
    SummaryRu = "Диагностика: перила на Harbor - где они и что встречают лучи через них"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $false }
    Body = {
        Step "railings round the map" {
            Send-Game host "coop_god 1"
            Pause-Game 4
            $m = New-Mark
            foreach ($p in @(@(2034, 2603, 108), @(2380, 3000, 103), @(1950, 2955, 101), @(2200, 2800, 105), @(2500, 3200, 100), @(2300, 3300, 100), @(1800, 2700, 110))) {
                Send-Game host ("coop_test_findobj " + $p[0] + " " + $p[1] + " " + $p[2] + " 350 rail")
                Pause-Game 1
            }
            Pause-Game 2
            $hits = @(Find-Log host '^\[CoopTest\] (findobj|brush|entity)' $m -All)
            foreach ($h in $hits) { Check $true $h.Text }
            Check ($hits.Count -gt 0) "the probe logged"
        }
    }
}
