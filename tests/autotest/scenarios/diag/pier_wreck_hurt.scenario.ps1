# companion-pier-wreck-fall runs under god: the hits go no further than the rules, it never
# flinches, crouches or goes down. In the user's game of 2026-10-26 it was hurt, "gets down where
# it is (hidden crouching)", and its Think returns before the put-back and the net when it is down.
# Here the same wreck with real damage (coop_god 2: only the host is safe). Does it get put back
# crouching? Where does a body end? Can the host revive it, and where does it stand then?
@{
    Name = "companion-pier-wreck-hurt"
    Tags = @("diag")
    SummaryRu = "Диагностика: разбитая машина падает на компаньона без бессмертия: раненый и упавший компаньон не остаётся под рельефом"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 2") }
    Params = @{
        Car = "Land.Asian_LTV1"; Start = @(2389.0, 2945.0, 102.3); HostAt = @(2401.0, 2896.0, 102.6); Park = @(2428.6, 2945.5, 105.3)
        Ways = @(4, 4, 4, 2, 4, 4, 4, 4, 2, 4, 4, 4, 4, 2, 4, 4, 4, 4, 2, 4, 4, 4, 4, 2, 4, 4, 4, 4, 2, 4, 4, 4, 4, 2, 4, 4, 4, 4, 2, 4); Watch = 4; Dipped = 100.9
    }
    Body = {
        param($P)
        $rx = '^\[CHK\] tr t=([\d.]+) me=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) vz=(-?[\d.]+) head=(-?[\d.]+) car=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) cv=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) d=([\d.]+)'
        Step "the pier cleared, the host away, the car a wreck, the trace set" {
            Send-Game host "coop_god 2"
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
            Send-Game host '#function AtWhere(tag) local c=System.GetEntityByName("Companion"); local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] %s host copy %.1f %.1f %.2f hp %d terrain %.2f, %.1f m from the host",tag,p.x,p.y,p.z,c.actor:GetHealth(),System.GetTerrainElevation({x=p.x,y=p.y,z=0}),c:GetDistance(g_localActorId))) end'
            Send-Game companion '#function AtOwn(tag) local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); System.LogAlways(string.format("[CHK] %s own %.1f %.1f %.2f hp %d terrain %.2f",tag,p.x,p.y,p.z,e.actor:GetHealth(),System.GetTerrainElevation({x=p.x,y=p.y,z=0}))) end'
            Send-Game companion ('#AtTr={on=false}; function AtTrTick() if not AtTr.on then return end local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); local x,y,z=p.x,p.y,p.z; local h=e:GetBonePos("Bip01 Head"); local hd=(h and h.z) and h.z-z or -1; local u=e:GetVelocity(); local vz=u and u.z or 0; local c=System.GetEntityByName("' + $P.Car + '"); local q=c:GetWorldPos(); local cx,cy,cz=q.x,q.y,q.z; local w=c:GetVelocity(); local wx,wy,wz=0,0,0; if w then wx,wy,wz=w.x,w.y,w.z end; local d=math.sqrt((cx-x)^2+(cy-y)^2); System.LogAlways(string.format("[CHK] tr t=%.3f me=%.2f,%.2f,%.3f vz=%.2f head=%.2f car=%.2f,%.2f,%.3f cv=%.1f,%.1f,%.1f d=%.2f",_time,x,y,z,vz,hd,cx,cy,cz,wx,wy,wz,d)); Script.SetTimer(1,AtTrTick) end')
            Send-Game companion "coop_agent_fps 20"
        }
        Step "the wreck on it, with real damage" {
            $s = $P.Start; $a = $P.Park; $h = $P.HostAt
            $n = 0; $downs = 0; $downUnder = 0; $downOwnUnder = 0; $notUp = 0; $upLow = 0; $snaps = 0; $nets = 0; $crouched = 0; $hurt = 0; $lowAlone = 0; $downFirst = 0; $setupDown = 0
            foreach ($way in $P.Ways) {
                $n++
                # (the hull's press still on its way can put it down right here, 261101-063514 before
                # try 35. SetHealth gives a body health and no life: "you are up again", but it stays a
                # body, z 101.28, for the rest of the run, which then says nothing. No game does that:
                # a revive goes through RevivePlayer. So health only for the living, and a body is revived.)
                for ($r = 1; $r -le 3; $r++) {
                    Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1); local c=System.GetEntityByName("Companion"); if c.actor:GetHealth()>0 then c.actor:SetHealth(200) end; g_gameRules.game:MovePlayer(c.id,{x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '},{x=0,y=0,z=0})')
                    Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1)')
                    Send-Agent "hold" | Out-Null
                    Pause-Game 2
                    $mS = New-Mark
                    Send-Game companion "#AtOwn('start')"
                    $so = Wait-Log companion '^\[CHK\] start own (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) hp (-?\d+)' 5 $mS
                    if (-not $so -or [int]$so.Match.Groups[4].Value -gt 0) { break }
                    $setupDown++
                    Send-Game host "coop_test_revive checkpoint"
                    [void](Wait-Log companion 'you are up again' 8 $mS)
                }
                Require ($so -and [int]$so.Match.Groups[4].Value -gt 0) "on its feet when try $n starts"
                $mA = New-Mark
                Send-Game companion '#AtTr.on=true; AtTrTick()'
                Pause-Game 0.5
                Send-Game host "#AtGo($way)"
                Pause-Game $P.Watch
                Send-Game companion '#AtTr.on=false'
                Pause-Game 0.3
                $rows = @(Find-Log companion $rx $mA -All)
                Require ($rows.Count -ge 10) "the trace ran in try $n"
                $low = 999.0; $drop = 0.0; $prev = $null; $firstLow = $null
                foreach ($row in $rows) {
                    $z = [double]$row.Match.Groups[4].Value
                    if ($z -lt $low) { $low = $z }
                    if (-not $firstLow -and $z -lt $P.Dipped) { $firstLow = $row }
                    if ($prev) { $st = [double]$prev.Match.Groups[4].Value - $z; if ($st -gt $drop) { $drop = $st } }
                    $prev = $row
                }
                $net = Count-Log companion 'out of the world' $mA
                $pushes = @(Find-Log companion 'pushed under the terrain' $mA -All)
                $snap = $pushes.Count
                $snaps += $snap; $nets += $net
                # the head over the feet in the frame before each put-back: standing 1.33-1.50, crouching about 1, prone about 0.35
                $heads = @()
                foreach ($e in $pushes) {
                    $b = @($rows | Where-Object { $_.No -lt $e.No } | Select-Object -Last 1)
                    if ($b.Count) { $heads += $b[0].Match.Groups[6].Value }
                }
                if (@($heads | Where-Object { [double]$_ -lt 1.2 }).Count) { $crouched++ }
                $hurtN = Count-Log companion 'hurt \(health' $mA
                if ($hurtN) { $hurt++ }
                $down = Find-Log companion 'you are down' $mA
                if ($firstLow -and -not $down -and $net -eq 0) { $lowAlone++ }
                $line = "try {0} way {1}: lowest own z {2:N2}, biggest step {3:N3}, net {4}, back on it {5} (head [{6}]), hurt {7}, down {8}" -f $n, $way, $low, $drop, $net, $snap, ($heads -join ' '), $hurtN, $(if ($down) { "YES" } else { "no" })
                if ($down) {
                    $downs++
                    if ($snap -eq 0 -and $firstLow) { $downFirst++ }
                    # a body settles; where in each game, and can the host get at it
                    Pause-Game 3
                    $mW = New-Mark
                    Send-Game host "#AtWhere('down')"
                    Send-Game companion "#AtOwn('down')"
                    $wh = Wait-Log host '^\[CHK\] down host copy (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) hp (-?\d+) terrain (-?[\d.]+)' 5 $mW
                    $wo = Wait-Log companion '^\[CHK\] down own (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) hp (-?\d+) terrain (-?[\d.]+)' 5 $mW
                    # (a hull pressing a body has its copy down to 1.06 m under the terrain, 261101-052513
                    # try 28, and the host revived it there: under by more is what would be wrong)
                    $hUnder = $wh -and ([double]$wh.Match.Groups[3].Value -lt [double]$wh.Match.Groups[5].Value - 1.5)
                    $oUnder = $wo -and ([double]$wo.Match.Groups[3].Value -lt [double]$wo.Match.Groups[5].Value - 1.5)
                    if ($hUnder) { $downUnder++ }
                    if ($oUnder) { $downOwnUnder++ }
                    $mR = New-Mark
                    # (the host put beside the hull can be pushed off it, 5 m in 261101-052513 try 29:
                    # then its press reaches nothing, so again)
                    $up = $null
                    for ($t = 1; $t -le 3 -and -not $up; $t++) {
                        Send-Game host "coop_test_revive near"
                        Pause-Game 0.7
                        Send-Game host "coop_test_revive press"
                        $up = Wait-Log companion 'you are up again' 8 $mR
                        Send-Game host "coop_test_revive release"
                    }
                    if (-not $up) {
                        $notUp++
                        Send-Game host "coop_test_revive checkpoint"
                        $up2 = Wait-Log companion 'you are up again' 8 $mR
                        $line += "; NOT revived by the host, the checkpoint: " + $(if ($up2) { "up" } else { "still down" })
                    }
                    Pause-Game 1.5
                    $mU = New-Mark
                    Send-Game companion "#AtOwn('up')"
                    $uo = Wait-Log companion '^\[CHK\] up own (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) hp (-?\d+) terrain (-?[\d.]+)' 5 $mU
                    if ($uo -and [double]$uo.Match.Groups[3].Value -lt [double]$uo.Match.Groups[5].Value - 1.0) { $upLow++ }
                    $line += "; " + $(if ($wh) { $wh.Text -replace '^\[CHK\] ', '' } else { 'no host line' }) + "; " + $(if ($wo) { $wo.Text -replace '^\[CHK\] ', '' } else { 'no own line' }) + "; " + $(if ($uo) { $uo.Text -replace '^\[CHK\] ', '' } else { 'no line after' })
                    Send-Game host ('#g_gameRules.game:MovePlayer(g_localActorId,{x=' + $h[0] + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0})')
                    Pause-Game 1
                }
                Check $true $line
            }
            Check $true ("{0} tries: hurt in {1}, back on it {2} (crouching or lower in {3} tries), net {4}, down {5} (host's copy under the terrain {6}, own game {7}), not revived by the host {8}, up but under the terrain {9}, down before a try began {10}" -f $n, $hurt, $snaps, $crouched, $nets, $downs, $downUnder, $downOwnUnder, $notUp, $upLow, $setupDown)
            Check ($lowAlone -eq 0) ("low with no net and not down: {0} tries" -f $lowAlone)
            Check ($downUnder -eq 0) ("the host's copy of a body is never under the terrain: {0}" -f $downUnder)
            Check ($notUp -eq 0) ("the host can always revive it: {0} not" -f $notUp)
            Check ($upLow -eq 0) ("revived it stands above the terrain: {0} not" -f $upLow)
        }
        Send-Agent "fire on" | Out-Null
    }
}
