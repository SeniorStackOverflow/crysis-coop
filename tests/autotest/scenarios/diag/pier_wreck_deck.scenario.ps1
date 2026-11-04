# companion-pier-wreck-fall stands on the part of Harbor's pier over the terrain. The user's fight
# of 2026-10-26 was also on the deck over the sea (x 2380-2385: "cover ... at 2380.3 2933.4"), where
# the terrain is far below: the put-back and the net go by the terrain, neither sees a push through
# the deck there. Does a hull get it through the deck? If so, is it stuck down there? Here, the wreck
# on it on the deck, at its 16 fps; through it: told to follow, how long to the host.
@{
    Name = "companion-pier-wreck-deck"
    Tags = @("diag")
    SummaryRu = "Диагностика: разбитая машина падает на компаньона на настиле причала над морем: продавливает ли настил и выбирается ли он"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; HostAt = @(2401.0, 2896.0, 102.6); Park = @(2428.6, 2945.5, 105.3)
        Spots = @(@(2383.0, 2940.5, 102.6), @(2381.0, 2935.0, 102.6)); Ways = @(4, 4, 2, 4, 4, 4, 2, 4, 4, 4, 2, 4, 4, 4, 2, 4); Watch = 4; Through = 1.5; Back = 45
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
        Step "the wreck on it on the deck, again and again" {
            $a = $P.Park
            $tot = 0; $through = 0; $stuck = 0; $backs = @(); $nets = 0
            foreach ($s in $P.Spots) {
                $mG = New-Mark
                Send-Game host ('#System.LogAlways(string.format("[CHK] spot %.1f %.1f: terrain %.2f",' + $s[0] + ',' + $s[1] + ',System.GetTerrainElevation({x=' + $s[0] + ',y=' + $s[1] + ',z=0})))')
                $g = Wait-Log host '^\[CHK\] spot .*terrain (-?[\d.]+)' 5 $mG
                Check $true ($(if ($g) { $g.Text -replace '^\[CHK\] ', '' } else { 'no terrain line' }))
                $n = 0
                foreach ($way in $P.Ways) {
                    $n++; $tot++
                    Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1); g_gameRules.game:MovePlayer(System.GetEntityByName("Companion").id,{x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '},{x=0,y=0,z=0})')
                    Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1)')
                    Send-Agent "hold" | Out-Null
                    Pause-Game 2
                    $mA = New-Mark
                    Send-Game companion '#AtTr.on=true; AtTrTick()'
                    Pause-Game 0.5
                    Send-Game host "#AtGo($way)"
                    Pause-Game $P.Watch
                    Send-Game companion '#AtTr.on=false'
                    Pause-Game 0.3
                    $rows = @(Find-Log companion $rx $mA -All)
                    Require ($rows.Count -ge 10) "the trace ran in spot $($s[0]) try $n"
                    $top = [double]$rows[0].Match.Groups[4].Value
                    $low = 999.0; $drop = 0.0; $prev = $null
                    foreach ($row in $rows) {
                        $z = [double]$row.Match.Groups[4].Value
                        if ($z -lt $low) { $low = $z }
                        if ($prev) { $st = [double]$prev.Match.Groups[4].Value - $z; if ($st -gt $drop) { $drop = $st } }
                        $prev = $row
                    }
                    $last = [double]$rows[-1].Match.Groups[4].Value
                    $went = $last -lt $top - $P.Through
                    $net = Count-Log companion 'out of the world' $mA
                    $snap = Count-Log companion 'pushed under the terrain' $mA
                    $nets += $net
                    Check $true ("spot {0} try {1} way {2}: stood at z {3:N2}, lowest {4:N2}, biggest step {5:N3}, at the end {6:N2}, net {7}, back on it {8}{9}" -f $s[0], $n, $way, $top, $low, $drop, $last, $net, $snap, $(if ($went) { "  THROUGH" } else { "" }))
                    if ($went) {
                        $through++
                        # down there, what now: as in a game, it follows the host
                        Send-Agent "follow" | Out-Null
                        $mF = New-Mark
                        $t0 = Get-Date
                        $came = $false
                        while (((Get-Date) - $t0).TotalSeconds -lt $P.Back) {
                            Pause-Game 3
                            $mQ = New-Mark
                            Send-Game host '#local c=System.GetEntityByName("Companion"); local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] where %.1f %.1f %.2f hp %d, %.1f m from the host",p.x,p.y,p.z,c.actor:GetHealth(),c:GetDistance(g_localActorId)))'
                            $q = Wait-Log host '^\[CHK\] where (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) hp (-?\d+), ([\d.]+) m from' 5 $mQ
                            if ($q -and [double]$q.Match.Groups[5].Value -lt 8.0) { $came = $true; break }
                        }
                        $sec = ((Get-Date) - $t0).TotalSeconds
                        $backs += [Math]::Round($sec)
                        if (-not $came) { $stuck++ }
                        Check $true ("  told to follow: {0} after {1:N0} s ({2}); its lines: {3}" -f $(if ($came) { "by the host" } else { "NOT by the host" }), $sec, $(if ($q) { $q.Text -replace '^\[CHK\] ', '' } else { 'no line' }), (@(Find-Log companion '^\[CoopAgent\] ' $mF -All | Select-Object -First 6 | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' }) -join ' | '))
                        Send-Agent "hold" | Out-Null
                    }
                }
            }
            Check $true ("{0} tries: through the deck {1}, of those not by the host in {2} s: {3}, net {4}, seconds to come back [{5}]" -f $tot, $through, $P.Back, $stuck, $nets, ($backs -join ' '))
            Check ($stuck -eq 0) "never stuck under the pier when told to follow"
        }
        Send-Agent "fire on" | Out-Null
    }
}
