# The squares its own ways are found on, in the rail tunnel of Onslaught, 200 m under
# the terrain: they started from the terrain, so they all lay on the mountain above,
# and a way "found" there led through the tank standing in the tunnel (it pressed
# against the hull and walked to and fro by the downed host, companion-crew-tank-hostout).
# Expected before: corners at z ~480, the tank's place free: FAIL. Fixed: on the
# tunnel's floor, z ~267, and the hull is in the way. Needs no companion.
@{
    Name = "companion-tunnel-grid"
    Tags = @("companion", "regress")
    SummaryRu = "В туннеле «Натиска» план компаньона строится по полу туннеля, а не по горе над ним, и видит танк"
    Session = @{ Fixture = "new:tank"; ReadyCommands = @("coop_god 1") }
    Params = @{ From = @(386.0, 2590.0, 266.9); Radius = 12; To = @(378.0, 2588.0, 266.9); Tank = @(378.6, 2592.7); FloorZ = 267.0 }
    Body = {
        param($P)
        Step "the squares from the east end of the tank to its south side" {
            Pause-Game 5
            $m = New-Mark
            $f = $P.From; $t = $P.To
            Send-Game host ("coop_test_grid {0} {1} {2} {3} {4} {5} {6}" -f $f[0], $f[1], $f[2], $P.Radius, $t[0], $t[1], $t[2])
            $way = Wait-Log host '\[CoopTest\] grid way from .*squares looked at' 10 $m
            Require ($null -ne $way) "the way was looked for"
            Check $true ($way.Text -replace '^.*grid way from ', 'way from ')
            $c0 = Wait-Log host '\[CoopTest\] grid corner 0: (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $m
            Require ($null -ne $c0) "it has a first corner"
            $z = [double]$c0.Match.Groups[3].Value
            Check ([Math]::Abs($z - $P.FloorZ) -lt 3.0) ("on the tunnel's floor: first corner at z {0:N1} (the floor {1}; the terrain above 482)" -f $z, $P.FloorZ)
            # the grid's rows: north first, one line each, '#' the body does not fit
            $n = 2 * $P.Radius * 2 + 1
            $x0 = $f[0] - $n * 0.25; $y0 = $f[1] - $n * 0.25
            $cx = [int][Math]::Floor(($P.Tank[0] - $x0) / 0.5); $cy = [int][Math]::Floor(($P.Tank[1] - $y0) / 0.5)
            Pause-Game 2
            $rows = @(Find-Log host '\[CoopTest\] grid\s+[+-][\d.]+ \|([^|]*)\|' $m -All)
            Require ($rows.Count -eq $n) ("all rows of the squares ({0} of {1})" -f $rows.Count, $n)
            $row = $rows[$n - 1 - $cy].Match.Groups[1].Value
            Check ($row[$cx] -eq '#') ("the tank is in the way: square at the tank's middle is '{0}'" -f $row[$cx])
            $bad = 0
            foreach ($c in @(Find-Log host '\[CoopTest\] grid corner \d+: (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' $m -All)) {
                $hx = [Math]::Abs([double]$c.Match.Groups[1].Value - $P.Tank[0]); $hy = [Math]::Abs([double]$c.Match.Groups[2].Value - $P.Tank[1])
                if ($hx -lt 2.0 -and $hy -lt 1.0) { $bad++ }
            }
            Check ($bad -eq 0) ("no corner of the way on the tank ({0})" -f $bad)
        }
    }
}
