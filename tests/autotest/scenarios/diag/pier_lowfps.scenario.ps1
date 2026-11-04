# The user's game of 2026-10-26 fell at 16 fps, crouched, with a burning wreck on it.
# A living capsule's way out of a moving hull goes by 2*dt*speed in one step (up to 1 m,
# disassembly), and it falls for good once its centre is under the terrain: measured by
# companion-pier-depth-ladder: feet under 100.8 standing, under 101.1 crouched. So at 16 fps
# a hull of 4-7 m/s can do it to a crouched capsule, at 120 fps never; standing it would
# take more than one contact gives. companion-pier-walk-crouch ran with the bot off, at
# 120 fps, so it could not see this. Here: the same wreck of the host's game, on the
# companion crouched before it comes, crouching after it came, or standing; at 16 fps
# (a Lua loop eats the frame: the bot's own limiter is off with the bot) and unlimited.
# Reading: under z 101 only at 16 fps and crouched: this is the way in.
@{
    Name = "companion-pier-lowfps"
    Tags = @("companion", "sync", "probe")
    SummaryRu = "Горящая машина падает на компаньона при 16 кадрах в секунду, как в игре 26.10, и при обычных кадрах, присевшего до удара, приседающего после и стоящего: уходит ли он под рельеф"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; Start = @(2389.0, 2945.0, 102.3); HostAt = @(2401.0, 2896.0, 102.6); Park = @(2428.6, 2945.5, 105.3)
        Rounds = @(16, 16, 16, 0); Orders = @("before", "after", "none"); Ways = @(1, 2, 3, 4); Watch = 5; Under = 101.0; Near = 2.8
    }
    Body = {
        param($P)
        $rx = '^\[CHK\] tr t=([\d.]+) me=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) vz=(-?[\d.]+) head=(-?[\d.]+) car=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) cv=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) d=([\d.]+)'
        Step "the pier cleared, the host away, the car a wreck, the traces set" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2388,y=2944,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            Send-Agent "hold" | Out-Null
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
            # the host's functions
            Send-Game host '#function AtImp(v,d,s) local m=v.GetMass and v:GetMass(); if not m or m<=0 then m=2320 end; v:AwakePhysics(1); v:AddImpulse(-1,v:GetCenterOfMassPos(),d,m*s) end'
            Send-Game host ('#function AtGo(k) local v=System.GetEntityByName("' + $P.Car + '"); local p=System.GetEntityByName("Companion"):GetWorldPos(); local x,y,z=p.x,p.y,p.z; local a,d,s; if k==1 then a={x=x,y=y+5.5,z=z+0.8}; d={x=0,y=-1,z=-0.05}; s=9 elseif k==2 then a={x=x,y=y,z=z+4.2}; d={x=0,y=0,z=-1}; s=0.1 elseif k==3 then a={x=x,y=y,z=z+3.6}; d={x=0,y=0,z=-1}; s=10 else a={x=x+4.5,y=y+1,z=z+3.2}; d={x=-0.8,y=-0.18,z=-0.57}; s=9 end; v:SetWorldPos(a); AtImp(v,d,s); System.LogAlways(string.format("[CHK] go way %d on %.1f %.1f %.1f from %.1f %.1f %.1f",k,x,y,z,a.x,a.y,a.z)) end')
            Send-Game host '#if not AtCollOn then AtCollOn=true; local f=g_gameRules.ProcessActorDamage; g_gameRules.ProcessActorDamage=function(s,h) if h and h.type=="collision" and h.target and h.target:GetName()=="Companion" then System.LogAlways(string.format("[CHK] coll by %s hit=%.1f",tostring(h.shooter and h.shooter:GetName()),h.damage or 0)) end return f(s,h) end end'
            Send-Game host ("coop_debug_physdump " + $P.Car)
            Send-Game companion ("coop_debug_physdump " + $P.Car)
            # how its physics steps
            Send-Game companion '#for _,n in ipairs({"sys_physics_CPU","p_fixed_timestep","p_max_substeps","p_time_granularity"}) do System.LogAlways("[CHK] cvar "..n.." = "..tostring(System.GetCVar(n))) end'
            # its own game: the bot off, the per-frame trace, the frame eater
            Send-Game companion "coop_agent 0"
            Send-Game companion "coop_test_key moveforward 0"
            Send-Game companion ('#AtTr={on=false,near=' + $P.Near + '}; function AtTrArm(d) if not AtTr.delay then return end if not AtTr.touch and d<AtTr.near then AtTr.touch=_time; System.LogAlways("[CHK] tr touch") end if AtTr.touch and not AtTr.done and _time-AtTr.touch>=AtTr.delay then AtTr.done=true; System.ExecuteCommand("coop_test_key crouch 1"); System.LogAlways("[CHK] tr order") end end')
            Send-Game companion ('#function AtTrTick() if not AtTr.on then return end local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); local x,y,z=p.x,p.y,p.z; local h=e:GetBonePos("Bip01 Head"); local hd=(h and h.z) and h.z-z or -1; local u=e:GetVelocity(); local vz=u and u.z or 0; local c=System.GetEntityByName("' + $P.Car + '"); local q=c:GetWorldPos(); local cx,cy,cz=q.x,q.y,q.z; local w=c:GetVelocity(); local wx,wy,wz=0,0,0; if w then wx,wy,wz=w.x,w.y,w.z end; local d=math.sqrt((cx-x)^2+(cy-y)^2); System.LogAlways(string.format("[CHK] tr t=%.3f me=%.2f,%.2f,%.3f vz=%.2f head=%.2f car=%.2f,%.2f,%.3f cv=%.1f,%.1f,%.1f d=%.2f",_time,x,y,z,vz,hd,cx,cy,cz,wx,wy,wz,d)); AtTrArm(d); Script.SetTimer(1,AtTrTick) end')
            Send-Game companion '#AtSlow={on=false,n=2000000,want=0.0625,last=0}; function AtSlowTick() if not AtSlow.on then return end local t=_time; local dt=t-AtSlow.last; AtSlow.last=t; if dt>0 then if dt<AtSlow.want then AtSlow.n=math.min(AtSlow.n*1.03+1000,80000000) else AtSlow.n=math.max(AtSlow.n*0.97,1000) end end for i=1,AtSlow.n do end Script.SetTimer(1,AtSlowTick) end'
            Start-Watch @()
            # the frame eater must reach about 16 fps before anything counts
            Send-Game companion '#AtSlow.want=0.0625; if not AtSlow.on then AtSlow.on=true; AtSlowTick() end'
            Pause-Game 8
            $mF = New-Mark
            Send-Game companion '#AtTr.delay=nil; AtTr.on=true; AtTrTick()'
            Pause-Game 3
            Send-Game companion '#AtTr.on=false'
            $r = @(Find-Log companion $rx $mF -All)
            Require ($r.Count -ge 5) "the per-frame trace runs on its own game"
            $span = [double]$r[-1].Match.Groups[1].Value - [double]$r[0].Match.Groups[1].Value
            $fps = if ($span -gt 0) { ($r.Count - 1) / $span } else { 0 }
            Check ($fps -ge 11 -and $fps -le 24) ("the frame eater holds {0:N0} fps" -f $fps)
        }
        Step "the wreck on it" {
            $n = 0
            $s = $P.Start; $a = $P.Park
            $stat = @{}
            foreach ($round in $P.Rounds) {
                if ($round -gt 0) { Send-Game companion ('#AtSlow.want=' + (1.0 / $round) + '; if not AtSlow.on then AtSlow.on=true; AtSlowTick() end') } else { Send-Game companion '#AtSlow.on=false' }
                foreach ($order in $P.Orders) { foreach ($way in $P.Ways) {
                    $n++
                    Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1)')
                    Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1)')
                    Pause-Game 2
                    if ($order -eq "before") { Send-Game companion "coop_test_key crouch 1"; Pause-Game 1 }
                    $mA = New-Mark
                    Send-Game companion ('#AtTr.on=true; AtTr.touch=nil; AtTr.done=false; AtTr.delay=' + $(if ($order -eq "after") { '0.6' } else { 'nil' }) + '; AtTrTick()')
                    Send-Game host "#AtGo($way)"
                    Pause-Game $P.Watch
                    Send-Game companion '#AtTr.on=false; System.ExecuteCommand("coop_test_key crouch 0")'
                    Pause-Game 0.3
                    $rows = @(Find-Log companion $rx $mA -All)
                    $low = 999.0; $firstLow = $null; $prev = $null; $before = $null; $drop = 0.0; $dropAt = ""; $headMin = 9.0; $dMin = 999.0; $vzMin = 0.0
                    foreach ($row in $rows) {
                        $z = [double]$row.Match.Groups[4].Value
                        $hd = [double]$row.Match.Groups[6].Value
                        $dd = [double]$row.Match.Groups[13].Value
                        $cvz = [double]$row.Match.Groups[12].Value
                        if ($dd -lt 3.5 -and $cvz -lt $vzMin) { $vzMin = $cvz }
                        if ($z -lt $low) { $low = $z }
                        if ($hd -gt 0 -and $hd -lt $headMin) { $headMin = $hd }
                        if ($dd -lt $dMin) { $dMin = $dd }
                        if (-not $firstLow -and $z -lt $P.Under) { $firstLow = $row; $before = $prev }
                        if ($prev) {
                            $step = [double]$prev.Match.Groups[4].Value - $z
                            if ($step -gt $drop) { $drop = $step; $dropAt = ("{0:N3}" -f $z) }
                        }
                        $prev = $row
                    }
                    $span = if ($rows.Count -gt 1) { [double]$rows[-1].Match.Groups[1].Value - [double]$rows[0].Match.Groups[1].Value } else { 0 }
                    $f = if ($span -gt 0) { ($rows.Count - 1) / $span } else { 0 }
                    $hits = @(Find-Log host '^\[CHK\] coll by (.*) hit=([\d.]+)' $mA -All)
                    $hitText = (@($hits | ForEach-Object { $_.Match.Groups[2].Value }) -join ' ')
                    $crouched = $headMin -lt 1.25
                    $contact = $hits.Count -gt 0 -or $dMin -lt 2.2
                    $ok = $contact -and ($order -eq "none" -or $crouched)
                    $key = "{0}/{1}" -f $(if ($round -gt 0) { "$round fps" } else { "free" }), $order
                    if (-not $stat.ContainsKey($key)) { $stat[$key] = @(0, 0, 0) }
                    $stat[$key][0]++
                    if ($ok) { $stat[$key][1]++ }
                    if ($firstLow) { $stat[$key][2]++ }
                    Check $true ("try {0} {1} way {2}: {3:N0} fps, lowest own z {4:N2}, biggest step {5:N3} to {6}, hull's fall {7:N1} m/s near it, hits [{8}], head {9}, closest {10:N1}, valid {11}{12}" -f $n, $key, $way, $f, $low, $drop, $dropAt, $vzMin, $hitText, $headMin, $dMin, $ok, $(if ($firstLow) { "  THROUGH" } else { "" }))
                    if ($firstLow) {
                        Check $true ("  frame before: " + $(if ($before) { $before.Text } else { '-' }))
                        Check $true ("  first low frame: " + $firstLow.Text)
                    }
                } }
            }
            Stop-Watch
            Send-Game host 'coop_debug_physdump ""'
            foreach ($k in ($stat.Keys | Sort-Object)) {
                Check $true ("{0}: {1} tries, {2} valid, under z {3}: {4}" -f $k, $stat[$k][0], $stat[$k][1], $P.Under, $stat[$k][2])
            }
        }
        Send-Game companion '#AtSlow.on=false'
        $s = $P.Start
        Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '})')
        Send-Game companion "coop_agent 1"
        Pause-Game 1
        Send-Agent "fire on" | Out-Null
    }
}
