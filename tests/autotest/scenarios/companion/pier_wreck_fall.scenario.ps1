# The user's game of 2026-10-26: a burning LTV fell on the companion on Harbor's pier and
# it went under the terrain, then down to drown. How (companion-pier-lowfps, frame by frame):
# at its game's 16 fps one physics step of a hull coming down at 7-9 m/s moves the capsule
# 0.5-1.4 m down; with the capsule's centre under the terrain nothing holds it any more
# (companion-pier-depth-ladder: feet under 100.8 standing, 101.1 crouched, terrain 102).
# Here the real bot on "hold" with its own frame limit, the hull of the host's game thrown
# on it again and again, every frame of its own game traced. Rounds at the limit it plays
# with (20, about 16 fps in fact) and at 60 for comparison.
# Expected before: some tries end far under the terrain and in the net ("out of the world",
# put by the host): FAIL. Fixed: pushed under, it is back on the terrain within a frame,
# where it stood: "pushed under the terrain", no net, no fall damage. With the hull lying
# on it (way 2) being put back is inside the hull, and it can be shoved down again, and a
# few put-backs in a row end in the net (by the host within a second, unhurt), so on way 2
# the net may come after a put-back, rarely; on way 4, the user's game, never. The longest
# steps measured: 3.03 m on way 2 (261101-024744 try 58), 2.61 m on way 4 (261101-042442
# try 7); the put-back's limit for a far step was 2.5 m then, the net took both.
@{
    Name = "companion-pier-wreck-fall"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "На компаньона на причале при его 16 кадрах падает разбитая машина: он не уходит под рельеф, а если его вдавило, сразу возвращается на поверхность там же"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; Start = @(2389.0, 2945.0, 102.3); HostAt = @(2401.0, 2896.0, 102.6); Park = @(2428.6, 2945.5, 105.3)
        Limits = @(20, 60, 20, 60, 20, 60, 20, 60); Ways = @(4, 2, 4, 4, 2, 4, 4, 2, 4, 4); Watch = 4; Dipped = 100.9; Deep = 100.0
    }
    Body = {
        param($P)
        $rx = '^\[CHK\] tr t=([\d.]+) me=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) vz=(-?[\d.]+) head=(-?[\d.]+) car=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) cv=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) d=([\d.]+)'
        Step "the pier cleared, the host away, the car a wreck, the trace set" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2388,y=2944,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            $h = $P.HostAt
            Send-Game host ('#g_gameRules.game:MovePlayer(g_localActorId,{x=' + $h[0] + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0})')
            $a = $P.Park
            $mC = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1); local p=v:GetWorldPos(); local x,y,z=p.x,p.y,p.z; for i=1,6 do v.vehicle:OnHit(v.id,g_localActorId,3000,{x=x,y=y,z=z+1},2.5,"explosion",true) end; System.LogAlways("[CHK] the car hit")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the car hit' 8 $mC)) "the car is hit"
            Pause-Game 3
            $mD = New-Mark
            Send-Game host ("coop_test_vehdamage " + $P.Car)
            $d = Wait-Log host ('^\[CoopTest\] vehicle ' + [regex]::Escape($P.Car) + ' damage .*destroyed (\d)') 5 $mD
            Require ($d -and $d.Match.Groups[1].Value -eq '1') "the car is a wreck"
            Send-Game host '#function AtImp(v,d,s) local m=v.GetMass and v:GetMass(); if not m or m<=0 then m=2320 end; v:AwakePhysics(1); v:AddImpulse(-1,v:GetCenterOfMassPos(),d,m*s) end'
            Send-Game host ('#function AtGo(k) local v=System.GetEntityByName("' + $P.Car + '"); local p=System.GetEntityByName("Companion"):GetWorldPos(); local x,y,z=p.x,p.y,p.z; local a,d,s; if k==2 then a={x=x,y=y,z=z+4.2}; d={x=0,y=0,z=-1}; s=0.1 else a={x=x+4.5,y=y+1,z=z+3.2}; d={x=-0.8,y=-0.18,z=-0.57}; s=9 end; v:SetWorldPos(a); AtImp(v,d,s); System.LogAlways(string.format("[CHK] go way %d on %.1f %.1f %.1f from %.1f %.1f %.1f",k,x,y,z,a.x,a.y,a.z)) end')
            # (under god the wreck's hits go no further than the game rules: written down here. A hit
            # by itself comes as "HIT ... (god, would be N)": the rules' OnHit has zeroed it before this)
            Send-Game host '#if not AtCollOn then AtCollOn=true; local f=g_gameRules.ProcessActorDamage; g_gameRules.ProcessActorDamage=function(s,h) if h and h.target and h.target:GetName()=="Companion" then if h.type=="collision" then System.LogAlways(string.format("[CHK] coll by %s hit=%.1f",tostring(h.shooter and h.shooter:GetName()),h.damage or 0)) end end return f(s,h) end end'
            Send-Game companion ('#AtTr={on=false}; function AtTrTick() if not AtTr.on then return end local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); local x,y,z=p.x,p.y,p.z; local h=e:GetBonePos("Bip01 Head"); local hd=(h and h.z) and h.z-z or -1; local u=e:GetVelocity(); local vz=u and u.z or 0; local c=System.GetEntityByName("' + $P.Car + '"); local q=c:GetWorldPos(); local cx,cy,cz=q.x,q.y,q.z; local w=c:GetVelocity(); local wx,wy,wz=0,0,0; if w then wx,wy,wz=w.x,w.y,w.z end; local d=math.sqrt((cx-x)^2+(cy-y)^2); System.LogAlways(string.format("[CHK] tr t=%.3f me=%.2f,%.2f,%.3f vz=%.2f head=%.2f car=%.2f,%.2f,%.3f cv=%.1f,%.1f,%.1f d=%.2f",_time,x,y,z,vz,hd,cx,cy,cz,wx,wy,wz,d)); Script.SetTimer(1,AtTrTick) end')
            Start-Watch @()
        }
        Step "the wreck on it, again and again" {
            $s = $P.Start; $a = $P.Park
            $n = 0; $stat = @{}; $backTries = 0; $selfBack = @(); $selfOther = @(); $netFall = 0; $netLying = 0; $netFirst = 0; $netLeft = 0; $netHit = 0; $lowAlone = 0; $backs = 0; $backOff = 0
            foreach ($limit in $P.Limits) {
                Send-Game companion "coop_agent_fps $limit"
                foreach ($way in $P.Ways) {
                    $n++
                    Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1); g_gameRules.game:MovePlayer(System.GetEntityByName("Companion").id,{x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '},{x=0,y=0,z=0})')
                    Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1)')
                    Send-Agent "hold" | Out-Null
                    Pause-Game 2
                    $mA = New-Mark
                    Send-Game companion '#AtTr.on=true; AtTrTick()'
                    Send-Game host "#AtGo($way)"
                    Pause-Game $P.Watch
                    # (low right now: the net takes about a second, its end is what counts)
                    $now = @(Find-Log companion $rx $mA -All)
                    if ($now.Count -and [double]$now[-1].Match.Groups[4].Value -lt $P.Dipped) { Pause-Game 2.5 }
                    Send-Game companion '#AtTr.on=false'
                    Pause-Game 0.3
                    $rows = @(Find-Log companion $rx $mA -All)
                    Require ($rows.Count -ge 20) "the trace ran in try $n"
                    $low = 999.0; $drop = 0.0; $prev = $null; $firstLow = $null; $before = $null
                    foreach ($row in $rows) {
                        $z = [double]$row.Match.Groups[4].Value
                        if ($z -lt $low) { $low = $z }
                        if (-not $firstLow -and $z -lt $P.Dipped) { $firstLow = $row; $before = $prev }
                        if ($prev) { $step = [double]$prev.Match.Groups[4].Value - $z; if ($step -gt $drop) { $drop = $step } }
                        $prev = $row
                    }
                    $span = if ($rows.Count -gt 1) { [double]$rows[-1].Match.Groups[1].Value - [double]$rows[0].Match.Groups[1].Value } else { 0 }
                    $f = if ($span -gt 0) { ($rows.Count - 1) / $span } else { 0 }
                    $hits = @(Find-Log host '^\[CHK\] coll by (.*) hit=([\d.]+)' $mA -All)
                    $net = Count-Log companion 'out of the world' $mA
                    $snap = Count-Log companion 'pushed under the terrain' $mA
                    $deep = $low -lt $P.Deep
                    $self = @(Find-Log host '^\[Coop\] HIT player Companion by Companion .*\(god, would be ([\d.]+)\)' $mA -All | ForEach-Object { $_.Match.Groups[1].Value })
                    if ($snap -gt 0) { $backTries++; $selfBack += $self } else { $selfOther += $self }
                    if ($net -gt 0) {
                        if ($way -eq 2) { $netLying++ } else { $netFall++ }
                        if ($snap -eq 0) { $netFirst++ }
                        $put = Find-Log host 'Companion fell out of the world: put back' $mA
                        if (-not $put -or [double]$rows[-1].Match.Groups[4].Value -lt 101.0 -or [Math]::Abs([double]$rows[-1].Match.Groups[5].Value) -gt 1.0) { $netLeft++ }
                        if ($put -and @(Find-Log host '^\[Coop\] HIT player Companion by Companion ' $mA -All | Where-Object { $_.No -gt $put.No }).Count) { $netHit++ }
                    } elseif ($firstLow) { $lowAlone++ }
                    # where it stood, on the terrain, in the very next frame
                    foreach ($e in @(Find-Log companion 'pushed under the terrain at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+), the terrain at (-?[\d.]+)' $mA -All)) {
                        $backs++
                        $next = @($rows | Where-Object { $_.No -gt $e.No } | Select-Object -First 1)
                        if (-not $next.Count -or [Math]::Abs([double]$next[0].Match.Groups[4].Value - [double]$e.Match.Groups[4].Value - 0.05) -gt 0.2 -or [Math]::Abs([double]$next[0].Match.Groups[2].Value - [double]$e.Match.Groups[1].Value) -gt 0.3 -or [Math]::Abs([double]$next[0].Match.Groups[3].Value - [double]$e.Match.Groups[2].Value) -gt 0.3) {
                            $backOff++
                            Check $true ("  put back elsewhere: " + $e.Text + " then " + $(if ($next.Count) { $next[0].Text } else { 'no row' }))
                        }
                    }
                    if (-not $stat.ContainsKey($limit)) { $stat[$limit] = @{ Tries = 0; Hit = 0; Dip = 0; Deep = 0; Net = 0; Snap = 0; Frames = 0.0 } }
                    $st = $stat[$limit]
                    $st.Tries++; $st.Frames += $f
                    if ($hits.Count) { $st.Hit++ }
                    if ($firstLow) { $st.Dip++ }
                    if ($deep) { $st.Deep++ }
                    $st.Net += $net; $st.Snap += $snap
                    Check $true ("try {0} limit {1} way {2}: {3:N0} fps, lowest own z {4:N2}, biggest step {5:N3}, {6} hits, net {7}, back on it {8}, hit by itself [{10}]{9}" -f $n, $limit, $way, $f, $low, $drop, $hits.Count, $net, $snap, $(if ($deep) { "  DEEP" } elseif ($firstLow) { "  DIP" } else { "" }), ($self -join ' '))
                    if ($firstLow) {
                        Check $true ("  frame before: " + $(if ($before) { $before.Text } else { '-' }))
                        Check $true ("  first low frame: " + $firstLow.Text)
                    }
                    if ($deep -or $net -gt 0) { Pause-Game 2 }
                }
            }
            Stop-Watch
            foreach ($k in ($stat.Keys | Sort-Object)) {
                $st = $stat[$k]
                Check $true ("limit {0} ({1:N0} fps): {2} tries, {3} with a hit, dipped under z {4}: {5}, deep under z {6}: {7}, net {8}, back on it {9}" -f $k, ($st.Frames / [Math]::Max(1, $st.Tries)), $st.Tries, $st.Hit, $P.Dipped, $st.Dip, $P.Deep, $st.Deep, $st.Net, $st.Snap)
            }
            $real = $stat[20]
            Check ($real.Snap + $real.Deep -gt 0) ("at its own limit the push came at least once, or this run says nothing ({0} back on it, {1} deep)" -f $real.Snap, $real.Deep)
            # (the build before the fix: 9 tries of 80 went down, all on way 4, each one first thing, with no put-back)
            Check ($netFall -eq 0) ("a falling hull never gets it to the net: {0} tries (9 of 80 before the fix)" -f $netFall)
            Check ($netLying -le 2) ("a hull lying on it, rarely: {0} tries" -f $netLying)
            Check ($netFirst -eq 0) ("no net without a put-back in the same try: {0} tries" -f $netFirst)
            Check ($lowAlone -eq 0) ("never under z {0} with no net on its way: {1} tries" -f $P.Dipped, $lowAlone)
            Check ($backOff -eq 0) ("put back where it stood, on the terrain, in the next frame: {0} of {1} not" -f $backOff, $backs)
            Check ($netLeft -eq 0) ("after the net it is by the host on the ground when the try ends: {0} of {1} tries not" -f $netLeft, ($netFall + $netLying))
            Check ($netHit -eq 0) ("the net deals no damage: {0} of {1} tries with a hit by itself after it" -f $netHit, ($netFall + $netLying))
            # The hull's own press gives the host's copy a hit by itself now and then with no put-back
            # (2 of 80 tries here, on the builds before the fix too: stops of 12-260 raw), so one can
            # land in a put-back's try by chance. If being put back counted as a landing it would be most of them
            Check $true ("hit by itself in tries with no put-back, not from it: [{0}]" -f ($selfOther -join ' '))
            Check ($selfBack.Count * 4 -le $backTries) ("being put back deals no fall damage: in {0} tries with a put-back, hit by itself [{1}]" -f $backTries, ($selfBack -join ' '))
        }
        Send-Game companion "coop_agent_fps 20"
        Send-Agent "fire on" | Out-Null
    }
}
