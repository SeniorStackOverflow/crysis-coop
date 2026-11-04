# All the tries of companion-pier-wreck-fall stand: on "hold" with nobody to fight it never gets
# down. In the user's game of 2026-10-26 it had just gone "hidden crouching", and the margin to the
# terrain is smaller so (companion-pier-depth-ladder: feet under 101.1 crouched, about 101.6 lying,
# 100.8 standing): lying, a hull pressing it flat (feet 101.5) has its centre under the terrain's line
# with no fall at all. Here the same wreck on it crouched and lying (coop_test_bot_stance).
@{
    Name = "companion-pier-wreck-stance"
    Tags = @("diag")
    SummaryRu = "Диагностика: разбитая машина падает на пригнувшегося и лежащего компаньона: он не уходит под рельеф"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; Start = @(2389.0, 2945.0, 102.3); HostAt = @(2401.0, 2896.0, 102.6); Park = @(2428.6, 2945.5, 105.3)
        Stances = @(@{ Name = "crouched"; Val = 1; HeadUnder = 1.25 }, @{ Name = "lying"; Val = 2; HeadUnder = 0.8 })
        Ways = @(4, 2, 4, 4, 2, 4, 4, 2, 4, 4, 4, 2, 4, 4, 2, 4, 4, 2, 4, 4); Watch = 4; Dipped = 100.9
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
            Send-Game host ('#function AtGo(k) local v=System.GetEntityByName("' + $P.Car + '"); local p=System.GetEntityByName("Companion"):GetWorldPos(); local x,y,z=p.x,p.y,p.z; local a,d,s; if k==2 then a={x=x,y=y,z=z+4.2}; d={x=0,y=0,z=-1}; s=0.1 else a={x=x+4.5,y=y+1,z=z+3.2}; d={x=-0.8,y=-0.18,z=-0.57}; s=9 end; v:SetWorldPos(a); AtImp(v,d,s); System.LogAlways(string.format("[CHK] go way %d on %.1f %.1f %.1f from %.1f %.1f %.1f",k,x,y,z,a.x,a.y,a.z)) end')
            Send-Game companion ('#AtTr={on=false}; function AtTrTick() if not AtTr.on then return end local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); local x,y,z=p.x,p.y,p.z; local h=e:GetBonePos("Bip01 Head"); local hd=(h and h.z) and h.z-z or -1; local u=e:GetVelocity(); local vz=u and u.z or 0; local c=System.GetEntityByName("' + $P.Car + '"); local q=c:GetWorldPos(); local cx,cy,cz=q.x,q.y,q.z; local w=c:GetVelocity(); local wx,wy,wz=0,0,0; if w then wx,wy,wz=w.x,w.y,w.z end; local d=math.sqrt((cx-x)^2+(cy-y)^2); System.LogAlways(string.format("[CHK] tr t=%.3f me=%.2f,%.2f,%.3f vz=%.2f head=%.2f car=%.2f,%.2f,%.3f cv=%.1f,%.1f,%.1f d=%.2f",_time,x,y,z,vz,hd,cx,cy,cz,wx,wy,wz,d)); Script.SetTimer(1,AtTrTick) end')
            Send-Game companion "coop_agent_fps 20"
        }
        Step "the wreck on it crouched and lying" {
            $s = $P.Start; $a = $P.Park
            foreach ($st in $P.Stances) {
                Send-Game companion "coop_test_bot_stance $($st.Val)"
                $n = 0; $inStance = 0; $snaps = 0; $backTries = 0; $nets = 0; $netFall = 0; $lowAlone = 0; $endLow = 0; $backOff = 0
                foreach ($way in $P.Ways) {
                    $n++
                    Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1); g_gameRules.game:MovePlayer(System.GetEntityByName("Companion").id,{x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '},{x=0,y=0,z=0})')
                    Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1)')
                    Send-Agent "hold" | Out-Null
                    Pause-Game 3
                    $mA = New-Mark
                    Send-Game companion '#AtTr.on=true; AtTrTick()'
                    Pause-Game 0.5
                    Send-Game host "#AtGo($way)"
                    Pause-Game $P.Watch
                    # (a net on its way: it comes in 0.5 s, the host's game puts it by the host)
                    Send-Game companion '#AtTr.on=false'
                    Pause-Game 0.3
                    $rows = @(Find-Log companion $rx $mA -All)
                    Require ($rows.Count -ge 10) "the trace ran in $($st.Name) try $n"
                    # (its head over its feet before the hull comes, to be sure of the stance)
                    $hd = [double]$rows[0].Match.Groups[6].Value
                    if ($hd -lt $st.HeadUnder) { $inStance++ }
                    $low = 999.0; $drop = 0.0; $prev = $null; $firstLow = $null
                    foreach ($row in $rows) {
                        $z = [double]$row.Match.Groups[4].Value
                        if ($z -lt $low) { $low = $z }
                        if (-not $firstLow -and $z -lt $P.Dipped) { $firstLow = $row }
                        if ($prev) { $d = [double]$prev.Match.Groups[4].Value - $z; if ($d -gt $drop) { $drop = $d } }
                        $prev = $row
                    }
                    $net = Count-Log companion 'out of the world' $mA
                    $pushes = @(Find-Log companion 'pushed under the terrain .* the terrain at (-?[\d.]+)' $mA -All)
                    $snaps += $pushes.Count; $nets += $net
                    if ($pushes.Count) { $backTries++ }
                    if ($net -gt 0 -and $way -ne 2) { $netFall++ }
                    if ($firstLow -and $net -eq 0) { $lowAlone++ }
                    $last = [double]$rows[-1].Match.Groups[4].Value
                    if ($last -lt $P.Dipped) { $endLow++ }
                    foreach ($e in $pushes) {
                        $nx = @($rows | Where-Object { $_.No -gt $e.No } | Select-Object -First 1)
                        if ($nx.Count -and [Math]::Abs([double]$nx[0].Match.Groups[4].Value - ([double]$e.Match.Groups[1].Value + 0.05)) -gt 0.2) { $backOff++ }
                    }
                    Check $true ("{0} try {1} way {2}: head {3:N2}, lowest own z {4:N2}, biggest step {5:N3}, at the end {6:N2}, net {7}, back on it {8}" -f $st.Name, $n, $way, $hd, $low, $drop, $last, $net, $pushes.Count)
                }
                Check ($inStance * 2 -ge $n) ("{0}: it was so when the hull came in {1} of {2} tries" -f $st.Name, $inStance, $n)
                Check $true ("{0}: {1} tries, back on it {2} times in {3} tries, net {4}" -f $st.Name, $n, $snaps, $backTries, $nets)
                Check ($netFall -eq 0) ("{0}: a falling hull never gets it to the net: {1} tries" -f $st.Name, $netFall)
                Check ($lowAlone -eq 0) ("{0}: never under z {1} with no net on its way: {2} tries" -f $st.Name, $P.Dipped, $lowAlone)
                Check ($endLow -eq 0) ("{0}: not under the terrain when a try ends: {1} tries" -f $st.Name, $endLow)
                Check ($backOff -eq 0) ("{0}: put back on the terrain in the next frame: {1} of {2} not" -f $st.Name, $backOff, $snaps)
            }
            Send-Game companion "coop_test_bot_stance 0"
        }
        Send-Agent "fire on" | Out-Null
    }
}
