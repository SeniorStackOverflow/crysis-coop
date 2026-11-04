# The user's game of 2026-10-26: "I get up on a van's roof with the strength,
# it tries to get to me from below and thrashes about". A vehicle was never a
# ledge to it (LedgeAhead leaves vehicles out since the boarding fix of
# 2026-10-25: it climbed onto the car the host sat in), so it went round the
# van for his feet. Here: an empty truck (or the LTV) parked on the road by the
# border gate (fixture harbor1025), the host up on it, the companion 8 m off,
# following. Expected on the dev build: no climb, round the van: FAIL. Fixed: up
# on the van's roof with a strength jump, or standing still below; never put
# next to him.
@{
    Name = "companion-roof-van"
    Tags = @("companion", "navigation", "regress")
    SummaryRu = "Хост на крыше пустого грузовика (как в игре 26.10): компаньон запрыгивает к нему силой или спокойно ждёт рядом, а не бегает вокруг"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ At = @(2104.2, 2971.5); Yaw = -0.887; Side = @(2097.0, 2966.0); Within = 35; UpBy = 30; MaxRound = 10; MaxStalls = 1 }
    Body = {
        param($P)
        function Get-D2($a, $c) { [Math]::Sqrt([Math]::Pow($a.X - $c.X, 2) + [Math]::Pow($a.Y - $c.Y, 2)) }
        Step "a van on the road by the gate, nobody about, the host up on it" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            Send-Game host '#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2104,y=2971,z=105},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)'
            # (an empty truck of theirs, the nearest; else the LTV the user drove)
            $mV = New-Mark
            Send-Game host ('#local best,bd=nil,1e9; for _,cls in ipairs({"Asian_truck","Asian_ltv"}) do if not best then for _,v in ipairs(System.GetEntitiesByClass(cls) or {}) do local veh=v.vehicle; local d=v:GetDistance(g_localActorId); local dead=false; pcall(function() dead=veh:IsDestroyed() end); if veh and not v:IsHidden() and not dead and d<bd then local empty=true; pcall(function() for s=1,8 do local seat=v.Seats and v.Seats[s]; if seat and seat.passengerId then empty=false end end end); if empty then best=v; bd=d end end end end end; if best then local p={x=' + $P.At[0] + ',y=' + $P.At[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.8; best:SetWorldPos(p); best:SetAngles({x=0,y=0,z=' + $P.Yaw + '}); best:AwakePhysics(1); System.LogAlways("[CHK] van "..best:GetName().." ("..best.class..")") else System.LogAlways("[CHK] van none") end')
            $v = Wait-Log host '^\[CHK\] van (\S+)' 8 $mV
            Require ($v -and $v.Match.Groups[1].Value -ne 'none') ("an empty van is there (" + $(if ($v) { $v.Text } else { 'no line' }) + ")")
            $script:van = $v.Match.Groups[1].Value
            Pause-Game 4
            # its top: the host on it (its middle, a ray down from above it)
            $mT = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $script:van + '"); local p=v:GetWorldPos(); local top=nil; if Physics.RayWorldIntersection({x=p.x,y=p.y,z=p.z+8},{x=0,y=0,z=-9},1,ent_rigid+ent_sleeping_rigid,g_localActorId,nil,g_HitTable)>0 then local h=g_HitTable[1]; if h and h.pos then top=h.pos.z end end; local g=System.GetTerrainElevation(p); System.LogAlways(string.format("[CHK] van top %.2f ground %.2f at %.2f %.2f", top or -1, g, p.x, p.y))')
            $tp = Wait-Log host '^\[CHK\] van top (-?[\d.]+) ground (-?[\d.]+) at (-?[\d.]+) (-?[\d.]+)' 5 $mT
            Require ($tp -and [double]$tp.Match.Groups[1].Value - [double]$tp.Match.Groups[2].Value -ge 1.6) ("its roof over the ground (" + $(if ($tp) { $tp.Text } else { 'no line' }) + ")")
            $script:top = @([double]$tp.Match.Groups[3].Value, [double]$tp.Match.Groups[4].Value, [double]$tp.Match.Groups[1].Value)
            Send-Agent "hold" | Out-Null
            $s = $P.Side; $t = $script:top
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $t[0] + ',y=' + $t[1] + ',z=' + ($t[2] + 0.3) + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + $s[0] + ',y=' + $s[1] + ',z=System.GetTerrainElevation({x=' + $s[0] + ',y=' + $s[1] + ',z=0})+0.4},{x=0,y=0,z=0}); pcall(function() c.actor:SetNanoSuitEnergy(200) end); System.LogAlways("[CHK] placed")')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=System.GetTerrainElevation({x=' + $s[0] + ',y=' + $s[1] + ',z=0})+0.4}); pcall(function() System.GetEntity(g_localActorId).actor:SetNanoSuitEnergy(200) end)')
            Send-Game host "coop_test_key jump 1"
            Pause-Game 0.3
            Send-Game host "coop_test_key jump 0"
            Pause-Game 3
            $mC = New-Mark
            Send-Game host '#local h=System.GetEntity(g_localActorId):GetWorldPos(); System.LogAlways(string.format("[CHK] host at %.1f %.1f %.1f",h.x,h.y,h.z))'
            $hz = Wait-Log host '^\[CHK\] host at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mC
            Require ($hz -and [double]$hz.Match.Groups[3].Value -ge $t[2] - 0.5) ("the host up on the van (" + $(if ($hz) { $hz.Text } else { 'no line' }) + ")")
            $script:goal = @([double]$hz.Match.Groups[1].Value, [double]$hz.Match.Groups[2].Value, [double]$hz.Match.Groups[3].Value)
            Start-Watch @() $script:goal
        }
        Step "following: the host up on the van" {
            $goal = $script:goal
            $m = New-Mark
            Send-Agent "follow" | Out-Null
            $end = (Get-Date).AddSeconds($P.Within)
            while ((Get-Date) -lt $end) {
                Pause-Game 1
                $w = @(Get-Watch $m)
                if ($w.Count -and $w[-1].Z -ge $goal[2] - 1.0 -and $w[-1].Dg -le 3.5) { Pause-Game 2; break }
            }
            Stop-Watch
            $w = @(Get-Watch $m)
            Require ($w.Count -ge 4) "the watch ran ($($w.Count) samples)"
            $tp = Find-Log host '^\[CoopAgent\] Companion caught up with ' $m
            $up = @($w | Where-Object { $_.Z -ge $goal[2] - 1.0 -and $_.Dg -le 3.5 } | Select-Object -First 1)
            $upT = if ($up.Count) { $up[0].T - $w[0].T } else { -1 }
            $walked = ($w | Measure-Object -Property Mv -Sum).Sum
            $stalls = Count-Log companion '^\[CoopAgent\] no nearer to Nomad for ' $m
            $round = 0.0
            for ($a = 0; $a -lt $w.Count; $a++) {
                $k = $a; $moved = 0.0
                while ($k + 1 -lt $w.Count -and (Get-D2 $w[$k + 1] $w[$a]) -le 4.0 -and $w[$k + 1].Dg -gt $w[$a].Dg - 2.0) { $k++; $moved += $w[$k].Mv }
                if ($moved -ge 3.0) { $round = [Math]::Max($round, $w[$k].T - $w[$a].T) }
            }
            $lines = @(Find-Log companion '^\[CoopAgent\] (Nomad is up on .*|climbs .*|up [\d.]+ m after .*|could not climb .*|no room over its head.*|waits for the suit.*|no way to its take-off.*)' $m -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            Check $true ("on the van {0}; walked {1:N1} m; going round {2:N1} s; 'no nearer' {3}" -f $(if ($upT -ge 0) { "after {0:N1} s" -f $upT } else { "never" }), $walked, $round, $stalls)
            Check $true ("its lines: " + $(if ($lines.Count) { ($lines | Select-Object -First 8) -join ' | ' } else { 'none' }))
            Check (-not $tp) ("never put next to the host" + $(if ($tp) { " (" + $tp.Text + ")" } else { "" }))
            Check ($round -le $P.MaxRound) ("going round within 4 m without getting 2 m nearer {0:N1} s (at most {1})" -f $round, $P.MaxRound)
            Check ($stalls -le $P.MaxStalls) "'no nearer to Nomad' stalls $stalls (at most $($P.MaxStalls))"
            Check ($upT -ge 0 -and $upT -le $P.UpBy) ("up on the van by the host on its own within $($P.UpBy) s" + $(if ($upT -ge 0) { " ({0:N1} s)" -f $upT } else { "" }))
        }
        Send-Agent "follow" | Out-Null
    }
}
