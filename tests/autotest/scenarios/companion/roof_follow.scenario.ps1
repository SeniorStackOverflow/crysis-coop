# The user's game of 2026-10-26 (Harbor, the forest village; companion.log
# 1295-1345, Game.log 935-982): Nomad got onto the canopy by the huts with a
# strength jump (roofwithpoles_full, its sheet 104.1-105.3 over the ground at
# 101), the companion went for his feet below: the host's way ended with a
# step 3 m up ("...;1956.1 2954.4 101.2;1955.7 2956.5 104.3"), its own squares
# saw only the ground under the roof - round the canopy and to and fro under
# it, "no nearer to Nomad", no climb (LedgeAhead looks 2.8 m up at most). The
# user: I get up on a canopy's roof, a van's, a building with the strength,
# it tries to get to me from below and thrashes about.
# Here, on a copy of that campaign (fixture harbor1025), nobody alive near the
# village: the host up on the canopy, the companion on the ground 10 m off,
# following. Expected on the dev build: no climb, going round under it, "no
# nearer" stalls (or put up next to him): FAIL. Fixed: up on the roof by
# itself (a strength jump from below an edge), or - no edge it can climb -
# standing still below in his sight; never put next to him. Then the host
# comes down: it comes down after him.
@{
    Name = "companion-roof-follow"
    Tags = @("companion", "navigation", "regress")
    SummaryRu = "Хост на крыше навеса (как в игре 26.10): компаньон сам запрыгивает силой с края или спокойно ждёт внизу - не мечется; хост спрыгнул - компаньон за ним"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Bottom = @(1942.0, 2960.0, 101.0); Top = @(1951.5, 2955.5, 105.0); Down = @(1945.0, 2963.0, 101.0)
        Within = 40; UpBy = 30; MaxRound = 10; MaxStalls = 1; DownBy = 15
    }
    Body = {
        param($P)
        $b = $P.Bottom
        $suits = @("speed", "strength", "cloak", "armor")
        # the ground (or a roof) under x y near z: a ray from 2.5 m above it 8 m down, else the terrain
        $G = 'local function G(x,y,z) if Physics.RayWorldIntersection({x=x,y=y,z=z+2.5},{x=0,y=0,z=-8},1,ent_terrain+ent_static+ent_rigid+ent_sleeping_rigid,g_localActorId,nil,g_HitTable)>0 then local h=g_HitTable[1]; if h and h.pos then return h.pos.z end end return System.GetTerrainElevation({x=x,y=y,z=0}) end; '
        function Get-D2($a, $c) { [Math]::Sqrt([Math]::Pow($a.X - $c.X, 2) + [Math]::Pow($a.Y - $c.Y, 2)) }
        function Get-Pt($v) { [pscustomobject]@{ X = $v[0]; Y = $v[1] } }
        # up by the goal: within 4.5 m, up on the roof (it slopes: its low edge
        # is 1.2 m under the ridge he stands on)
        function Test-Up($S, $Goal) { $S.Z -ge $Goal[2] - 1.6 -and $S.Dg -ge 0 -and $S.Dg -le 4.5 }
        # the 10 Hz trace on the host
        function Get-JTrace($Since) {
            $rx = '^\[CHK\] j t=([\d.]+) pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) fly=(\d) suit=(-?\d+) en=(-?[\d.]+)'
            @(Find-Log host $rx $Since -All | ForEach-Object { $g = $_.Match.Groups
                [pscustomobject]@{ No = $_.No; T = [double]$g[1].Value; X = [double]$g[2].Value; Y = [double]$g[3].Value; Z = [double]$g[4].Value; Fly = [int]$g[5].Value; Suit = [int]$g[6].Value; En = [double]$g[7].Value } })
        }
        # jumps: off the ground and >= 0.4 m up; how high, where it came down
        function Get-Jumps($J) {
            $out = @(); $i = 1
            while ($i -lt $J.Count) {
                if ($J[$i].Fly -eq 1 -and $J[$i - 1].Fly -eq 0) {
                    $s = $J[$i - 1]; $peak = $s.Z; $k = $i
                    while ($k -lt $J.Count - 1 -and $J[$k].Fly -eq 1) { if ($J[$k].Z -gt $peak) { $peak = $J[$k].Z }; $k++ }
                    $e = $J[[Math]::Min($k + 3, $J.Count - 1)]
                    if ($peak - $s.Z -ge 0.4) { $out += [pscustomobject]@{ T = $s.T; Up = $peak - $s.Z; Landed = $e.Z - $s.Z; Suit = $s.Suit; En = $s.En } }
                    $i = $k + 1
                } else { $i++ }
            }
            return $out
        }
        # the longest stretch going round (or standing) within 4 m without getting 2 m nearer, while it moves
        function Get-RoundSeconds($W) {
            $best = 0.0
            for ($a = 0; $a -lt $W.Count; $a++) {
                $k = $a; $moved = 0.0
                while ($k + 1 -lt $W.Count -and (Get-D2 $W[$k + 1] $W[$a]) -le 4.0 -and $W[$k + 1].Dg -gt $W[$a].Dg - 2.0) { $k++; $moved += $W[$k].Mv }
                # (standing still in one place is waiting, not going round)
                if ($moved -ge 3.0) { $best = [Math]::Max($best, $W[$k].T - $W[$a].T) }
            }
            return $best
        }
        function Set-Places($HostAt, [string]$Tag) {
            Send-Agent "hold" | Out-Null
            $mP = New-Mark
            Send-Game host ('#' + $G + 'local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $HostAt[0] + ',y=' + $HostAt[1] + ',z=G(' + ($HostAt -join ',') + ')+0.3},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + $b[0] + ',y=' + $b[1] + ',z=G(' + ($b -join ',') + ')+0.3},{x=0,y=0,z=0}); pcall(function() c.actor:SetNanoSuitEnergy(200) end); System.LogAlways("[CHK] placed ' + $Tag + '")')
            Require ($null -ne (Wait-Log host '^\[CHK\] placed ' 5 $mP)) "$Tag`: both put there"
            for ($try = 0; $try -lt 2; $try++) {
                Send-Game companion ('#' + $G + 'System.GetEntity(g_localActorId):SetWorldPos({x=' + $b[0] + ',y=' + $b[1] + ',z=G(' + ($b -join ',') + ')+0.3})')
                Pause-Game 0.5
                $mA = New-Mark
                Send-Agent ("goto " + ($b -join " ")) | Out-Null
                if (Wait-Log companion '^\[CoopAgent\] arrived: holding there' 25 $mA) { break }
                Send-Agent "hold" | Out-Null
                Send-Game host ('#' + $G + 'local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(c.id,{x=' + $b[0] + ',y=' + $b[1] + ',z=G(' + ($b -join ',') + ')+0.3},{x=0,y=0,z=0})')
                Pause-Game 2
            }
            Send-Game companion '#pcall(function() System.GetEntity(g_localActorId).actor:SetNanoSuitEnergy(200) end)'
            # (the companion's game takes the host's new place only once he moves: a jump on the spot)
            Send-Game host "coop_test_key jump 1"
            Pause-Game 0.3
            Send-Game host "coop_test_key jump 0"
            Pause-Game 3
            $mC = New-Mark
            Send-Game companion '#local n=System.GetEntityByName("Nomad"); if n then local p=n:GetWorldPos(); System.LogAlways(string.format("[CHK] sees the host at %.1f %.1f %.1f",p.x,p.y,p.z)) end'
            $sees = Wait-Log companion '^\[CHK\] sees the host at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mC
            $seenOff = if ($sees) { [Math]::Sqrt([Math]::Pow([double]$sees.Match.Groups[1].Value - $HostAt[0], 2) + [Math]::Pow([double]$sees.Match.Groups[2].Value - $HostAt[1], 2)) } else { 99 }
            Require ($seenOff -lt 3.0) ("$Tag`: the companion's game sees the host there (" + $(if ($sees) { $sees.Text } else { 'no line' }) + ")")
            $mS = New-Mark
            Send-Game host '#local h=System.GetEntity(g_localActorId):GetWorldPos(); System.LogAlways(string.format("[CHK] host at %.1f %.1f %.1f",h.x,h.y,h.z))'
            Pause-Game 1.5
            $hz = Find-Log host '^\[CHK\] host at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' $mS -Last
            $w = @(Get-Watch $mS)
            $c = if ($w.Count) { $w[-1] } else { $null }
            $off = if ($c) { Get-D2 $c (Get-Pt $b) } else { 99 }
            Require ($hz -and [double]$hz.Match.Groups[3].Value -ge $HostAt[2] - 0.8) ("$Tag`: the host on top (" + $(if ($hz) { $hz.Text } else { 'no line' }) + ")")
            Require ($c -and $off -lt 2.0 -and $c.Z -le $b[2] + 0.8) ("$Tag`: the companion below ({0:N1} m from its spot, z {1:N1})" -f $off, $(if ($c) { $c.Z } else { 0 }))
            return [double]$hz.Match.Groups[3].Value
        }

        Step "the forest village: nobody alive near it, the canopy's shape, the places" {
            Send-Game host "coop_god 1"
            Pause-Game 8
            Send-Game host '#local p={x=1951,y=2955,z=101}; local k=0; for _,e in ipairs(System.GetEntitiesInSphere(p,300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then local q={x=1650+k*4,y=2650,z=0}; q.z=System.GetTerrainElevation(q)+0.3; e:SetWorldPos(q); g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] soldiers taken off and shot: "..k)'
            $t = $P.Top
            $mR = New-Mark
            Send-Game host ('#' + $G + 'System.LogAlways(string.format("[CHK] roof %.2f ground %.2f", G(' + ($t -join ',') + '), System.GetTerrainElevation({x=' + $t[0] + ',y=' + $t[1] + ',z=0})))')
            $r = Wait-Log host '^\[CHK\] roof (-?[\d.]+) ground (-?[\d.]+)' 5 $mR
            Require ($r -and [double]$r.Match.Groups[1].Value - [double]$r.Match.Groups[2].Value -ge 2.5) ("the canopy is there over the ground (" + $(if ($r) { $r.Text } else { 'no line' }) + ")")
            Start-Watch @() $P.Top
            $script:roofZ = Set-Places $P.Top "the user's canopy"
            Send-Game companion "coop_test_grid $($b[0]) $($b[1]) $($b[2]) 10 $($t[0]) $($t[1]) $($t[2])"
            Send-Game host "coop_test_path Companion"
        }
        Step "following: the host up on the canopy" {
            $goal = @($P.Top[0], $P.Top[1], $script:roofZ)
            Set-WatchGoal $goal
            Send-Game host '#AtJ=true; function AtJTick() if not AtJ then return end local c=System.GetEntityByName("Companion"); if c and c.actor then local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] j t=%.2f pos=%.2f,%.2f,%.2f fly=%d suit=%d en=%.0f",_time,p.x,p.y,p.z,c.actor:IsFlying() and 1 or 0,c.actor:GetNanoSuitMode(),c.actor:GetNanoSuitEnergy())) end Script.SetTimer(100,AtJTick) end; AtJTick()'
            $m = New-Mark
            Send-Agent "follow" | Out-Null
            $end = (Get-Date).AddSeconds($P.Within)
            while ((Get-Date) -lt $end) {
                Pause-Game 1
                $w = @(Get-Watch $m)
                if ($w.Count -and (Test-Up $w[-1] $goal)) { Pause-Game 2; break }
            }
            Send-Game host '#AtJ=false'
            $script:upMark = New-Mark
            $w = @(Get-Watch $m)
            Require ($w.Count -ge 4) "the watch ran ($($w.Count) samples)"
            $tp = Find-Log host '^\[CoopAgent\] Companion caught up with ' $m
            $s0 = $w[0]
            $up = @($w | Where-Object { Test-Up $_ $goal } | Select-Object -First 1)
            $upT = if ($up.Count) { $up[0].T - $s0.T } else { -1 }
            $till = if ($up.Count) { @($w | Where-Object { $_.No -le $up[0].No }) } else { $w }
            $walked = ($till | Measure-Object -Property Mv -Sum).Sum
            $round = Get-RoundSeconds $till
            $stalls = Count-Log companion '^\[CoopAgent\] no nearer to Nomad for ' $m
            $jumps = @(Get-Jumps @(Get-JTrace $m))
            $lines = @(Find-Log companion '^\[CoopAgent\] (Nomad is up on .*|climbs .*|up [\d.]+ m after .*|could not climb .*|no room over its head.*|waits for the suit.*|no way to its take-off.*|stops climbing.*)' $m -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            Check $true ("start {0:N1} m off; on the roof {1}; walked {2:N1} m; going round {3:N1} s; 'no nearer' {4}; ways round planned {5}; host ways {6}" -f $s0.Dg,
                $(if ($upT -ge 0) { "after {0:N1} s" -f $upT } else { "never" }), $walked, $round, $stalls,
                (Count-Log companion '^\[CoopAgent\] a way round to Nomad close by: ' $m), (Count-Log host '^\[CoopAgent\] a way for Companion: ' $m))
            Check $true ("its lines: " + $(if ($lines.Count) { ($lines | Select-Object -First 8) -join ' | ' } else { 'none' }))
            Check $true ("jumps: " + $(if ($jumps.Count) { ($jumps | ForEach-Object { "up {0:N1} m, down at {1:N1} m, {2} {3:N0}" -f $_.Up, $_.Landed, $suits[[Math]::Max(0, $_.Suit)], $_.En }) -join ' | ' } else { "none" }))
            Check (-not $tp) ("never put next to the host" + $(if ($tp) { " (" + $tp.Text + ")" } else { "" }))
            Check ($round -le $P.MaxRound) ("going round within 4 m without getting 2 m nearer {0:N1} s (at most {1})" -f $round, $P.MaxRound)
            Check ($stalls -le $P.MaxStalls) "'no nearer to Nomad' stalls $stalls (at most $($P.MaxStalls))"
            Check ($upT -ge 0 -and $upT -le $P.UpBy) ("up on the roof by the host on its own within $($P.UpBy) s" + $(if ($upT -ge 0) { " ({0:N1} s)" -f $upT } else { "" }))
        }
        Step "the host comes down: it comes down after him" {
            $d = $P.Down
            $m = New-Mark
            Send-Game host ('#' + $G + 'g_gameRules.game:MovePlayer(g_localActorId,{x=' + $d[0] + ',y=' + $d[1] + ',z=G(' + ($d -join ',') + ')+0.3},{x=0,y=0,z=0})')
            Pause-Game 0.5
            Send-Game host "coop_test_key jump 1"
            Pause-Game 0.3
            Send-Game host "coop_test_key jump 0"
            Set-WatchGoal $d
            $end = (Get-Date).AddSeconds($P.DownBy)
            $near = $null
            while ((Get-Date) -lt $end) {
                Pause-Game 1
                $w = @(Get-Watch $m)
                if ($w.Count -and $w[-1].Z -le $d[2] + 0.8 -and $w[-1].Dh -le 6.0) { $near = $w[-1]; break }
            }
            $tp = Find-Log host '^\[CoopAgent\] Companion caught up with ' $m
            $lines = @(Find-Log companion '^\[CoopAgent\] (down off .*|Nomad is down again.*|up with Nomad.*|a walk up to.*)' $m -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            Check $true ("its lines: " + $(if ($lines.Count) { $lines -join ' | ' } else { 'none' }))
            Check (-not $tp) "never put next to the host"
            Check ($null -ne $near) ("down by the host within $($P.DownBy) s" + $(if ($near) { " ({0:N1} m off, z {1:N1})" -f $near.Dh, $near.Z } else { "" }))
        }
        Stop-Watch
        Send-Agent "follow" | Out-Null
    }
}
