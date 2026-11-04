# Try 58 of 261101-024744: the hull at rest on the companion for 6 s, then a shove of 1.5 m down with
# nothing moving, put back inside the hull, shoved 3 m, the net. The other tries reset the hull after
# 3-10 s: how often does a hull lying on it do that, left there a minute? Here, on the terrain part of
# Harbor's pier, a minute each, on hold; the trace is on all the time.
@{
    Name = "companion-pier-wreck-lying"
    Tags = @("diag")
    SummaryRu = "Диагностика: разбитая машина лежит на компаньоне минуту: как часто выдавливает вниз и чем это кончается"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; Start = @(2389.0, 2945.0, 102.3); HostAt = @(2401.0, 2896.0, 102.6); Park = @(2428.6, 2945.5, 105.3)
        Limits = @(20, 20, 60, 20, 20, 60, 20, 20); Watch = 60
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
            Send-Game host '#function AtImp(v,d,s) local m=v.GetMass and v:GetMass(); if not m or m<=0 then m=2320 end; v:AwakePhysics(1); v:AddImpulse(-1,v:GetCenterOfMassPos(),d,m*s) end'
            Send-Game host ('#function AtGo() local v=System.GetEntityByName("' + $P.Car + '"); local p=System.GetEntityByName("Companion"):GetWorldPos(); local x,y,z=p.x,p.y,p.z; v:SetWorldPos({x=x,y=y,z=z+4.2}); AtImp(v,{x=0,y=0,z=-1},0.1); System.LogAlways(string.format("[CHK] the car over %.1f %.1f %.1f",x,y,z)) end')
            Send-Game companion ('#AtTr={on=false}; function AtTrTick() if not AtTr.on then return end local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); local x,y,z=p.x,p.y,p.z; local h=e:GetBonePos("Bip01 Head"); local hd=(h and h.z) and h.z-z or -1; local u=e:GetVelocity(); local vz=u and u.z or 0; local c=System.GetEntityByName("' + $P.Car + '"); local q=c:GetWorldPos(); local cx,cy,cz=q.x,q.y,q.z; local w=c:GetVelocity(); local wx,wy,wz=0,0,0; if w then wx,wy,wz=w.x,w.y,w.z end; local d=math.sqrt((cx-x)^2+(cy-y)^2); System.LogAlways(string.format("[CHK] tr t=%.3f me=%.2f,%.2f,%.3f vz=%.2f head=%.2f car=%.2f,%.2f,%.3f cv=%.1f,%.1f,%.1f d=%.2f",_time,x,y,z,vz,hd,cx,cy,cz,wx,wy,wz,d)); Script.SetTimer(1,AtTrTick) end')
        }
        Step "a minute under it" {
            $s = $P.Start; $a = $P.Park
            $n = 0; $snaps = 0; $nets = 0; $endLow = 0; $lay = 0
            foreach ($limit in $P.Limits) {
                $n++
                Send-Game companion "coop_agent_fps $limit"
                Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1); g_gameRules.game:MovePlayer(System.GetEntityByName("Companion").id,{x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '},{x=0,y=0,z=0})')
                Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1)')
                Send-Agent "hold" | Out-Null
                Pause-Game 2
                $mA = New-Mark
                Send-Game companion '#AtTr.on=true; AtTrTick()'
                Pause-Game 0.5
                Send-Game host "#AtGo()"
                Pause-Game $P.Watch
                Send-Game companion '#AtTr.on=false'
                Pause-Game 0.3
                $rows = @(Find-Log companion $rx $mA -All)
                Require ($rows.Count -ge 100) "the trace ran in try $n"
                $near = @($rows | Where-Object { [double]$_.Match.Groups[13].Value -lt 2.5 }).Count
                if ($near -gt 200) { $lay++ }
                $pushes = @(Find-Log companion 'pushed under the terrain' $mA -All)
                $net = Count-Log companion 'out of the world' $mA
                $snaps += $pushes.Count; $nets += $net
                $last = $rows[-1].Match
                $lastZ = [double]$last.Groups[4].Value
                if ($lastZ -lt 100.9) { $endLow++ }
                # (which frame, how long after the hull lay down, what the hull's copy did just before)
                $when = @()
                foreach ($e in $pushes) {
                    $b = @($rows | Where-Object { $_.No -lt $e.No } | Select-Object -Last 1)
                    if ($b.Count) { $when += ("t={0} z={1} car={2},{3},{4}" -f $b[0].Match.Groups[1].Value, $b[0].Match.Groups[4].Value, $b[0].Match.Groups[7].Value, $b[0].Match.Groups[8].Value, $b[0].Match.Groups[9].Value) }
                }
                Check $true ("try {0} limit {1}: {2} frames, hull within 2.5 m in {3}, back on it {4}, net {5}, at the end z {6:N2} d {7}; pushes: {8}" -f $n, $limit, $rows.Count, $near, $pushes.Count, $net, $lastZ, $last.Groups[13].Value, ($when -join ' | '))
            }
            Check ($lay -ge 4) ("the hull really lay on it in at least 4 tries ({0} of {1})" -f $lay, $n)
            Check $true ("{0} minutes: back on it {1}, net {2}" -f $n, $snaps, $nets)
            Check ($endLow -eq 0) ("never left under the terrain at the end: {0} tries" -f $endLow)
            Send-Game companion "coop_agent_fps 20"
        }
        Send-Agent "fire on" | Out-Null
    }
}
