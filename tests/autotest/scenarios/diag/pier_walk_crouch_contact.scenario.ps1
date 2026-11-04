# The one sequence never tried (user's game 2026-10-26): the companion WALKING south
# along x 2388.7 on the terrain, a wreck runs into it at about 8 m/s and keeps leaning
# on it (1-2 m/s contacts), and a REAL crouch comes 0.3-1.8 s after the first touch.
# Matched control: same try, walking stops at the same moment, no crouch.
# Every frame of its own game is logged ("[CHK] tr"), with its local copy of the wreck.
# coop_god 1 (no SetMaxHealth: fall damage scales with max health and killed the last
# run at try 2, 261031-222107 at_host.log:1081-1083). Under god the physics still runs,
# only the DAMAGE line is gone, so the host logs each collision hit itself ("[CHK] coll").
# coop_agent 0 on the companion's game: see pier_depth_ladder for why and what it costs.
# Reading: a try counts only with a collision line and (key tries) head < 1.25 on the host.
#   through with the key, none without: crouch during contact is the trigger.
#   through in both: the hull and the walk, crouch is not needed.
#   none in all valid tries: this cause drops, go to the placed-hull ladder.
@{
    Name = "companion-pier-walk-crouch"
    Tags = @("companion", "sync", "probe")
    SummaryRu = "Компаньон идёт по причалу, горящая машина бьёт его и наваливается, и он по-настоящему приседает после удара: проваливается ли он под рельеф (с контрольными попытками без приседания)"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; Start = @(2388.7, 2948.5, 102.3); HostAt = @(2401.0, 2896.0, 102.6); Park = @(2428.6, 2945.5, 105.3)
        Ways = @(1, 2); Delays = @(0.3, 0.8, 1.3, 1.8); Reps = 3; Speed = 10; Lean = 2; Near = 3.2; Watch = 6; Under = 101.0; MinValid = 10
    }
    Body = {
        param($P)
        $rx = '^\[CHK\] tr t=([\d.]+) me=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) vz=(-?[\d.]+) head=(-?[\d.]+) car=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) .* d=([\d.]+)'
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
            Send-Game host '#function AtLeanTick() if AtLean.n<=0 then return end AtLean.n=AtLean.n-1; local v=System.GetEntity(AtLean.v); local q=v:GetWorldPos(); local qx,qy=q.x,q.y; local p=System.GetEntityByName("Companion"):GetWorldPos(); local dx,dy=p.x-qx,p.y-qy; local l=math.sqrt(dx*dx+dy*dy); if l>0.01 then AtImp(v,{x=dx/l,y=dy/l,z=-0.1},AtLean.s) end; Script.SetTimer(250,AtLeanTick) end'
            Send-Game host ('#function AtGo(k,speed,lean) local v=System.GetEntityByName("' + $P.Car + '"); local p=System.GetEntityByName("Companion"):GetWorldPos(); local x,y,z=p.x,p.y,p.z; local a,d; if k==1 then a={x=x,y=y+7,z=z+1.2}; d={x=0,y=-1,z=0} else a={x=x+9,y=y-3,z=z+1.2}; d={x=-1,y=0,z=0} end; v:SetWorldPos(a); AtImp(v,d,speed); AtLean={v=v.id,s=lean,n=16}; Script.SetTimer(700,AtLeanTick); System.LogAlways(string.format("[CHK] go way %d from %.1f %.1f %.1f",k,a.x,a.y,a.z)) end')
            Send-Game host '#if not AtCollOn then AtCollOn=true; local f=g_gameRules.ProcessActorDamage; g_gameRules.ProcessActorDamage=function(s,h) if h and h.type=="collision" and h.target and h.target:GetName()=="Companion" then System.LogAlways(string.format("[CHK] coll by %s hit=%.1f",tostring(h.shooter and h.shooter:GetName()),h.damage or 0)) end return f(s,h) end end'
            # both games log the wreck's states: [CoopVeh>] sent, [CoopVeh<] received with the copy's place
            Send-Game host ("coop_debug_physdump " + $P.Car)
            Send-Game companion ("coop_debug_physdump " + $P.Car)
            # its own game: the bot off, the per-frame trace
            Send-Game companion "coop_agent 0"
            Send-Game companion "coop_test_key moveforward 0"
            Send-Game companion ('#AtTr={on=false,near=' + $P.Near + '}; function AtTrArm(d) if not AtTr.delay then return end if not AtTr.touch and d<AtTr.near then AtTr.touch=_time; System.LogAlways("[CHK] tr touch") end if AtTr.touch and not AtTr.done and _time-AtTr.touch>=AtTr.delay then AtTr.done=true; System.ExecuteCommand("coop_test_key moveforward 0"); if AtTr.key then System.ExecuteCommand("coop_test_key crouch 1") end; System.LogAlways("[CHK] tr order") end end')
            Send-Game companion ('#function AtTrTick() if not AtTr.on then return end local e=System.GetEntity(g_localActorId); local p=e:GetWorldPos(); local x,y,z=p.x,p.y,p.z; local h=e:GetBonePos("Bip01 Head"); local hd=(h and h.z) and h.z-z or -1; local u=e:GetVelocity(); local vz=u and u.z or 0; local c=System.GetEntityByName("' + $P.Car + '"); local q=c:GetWorldPos(); local cx,cy,cz=q.x,q.y,q.z; local w=c:GetVelocity(); local wx,wy,wz=0,0,0; if w then wx,wy,wz=w.x,w.y,w.z end; local d=math.sqrt((cx-x)^2+(cy-y)^2); System.LogAlways(string.format("[CHK] tr t=%.3f me=%.2f,%.2f,%.3f vz=%.2f head=%.2f car=%.2f,%.2f,%.3f cv=%.1f,%.1f,%.1f d=%.2f",_time,x,y,z,vz,hd,cx,cy,cz,wx,wy,wz,d)); AtTrArm(d); Script.SetTimer(1,AtTrTick) end')
            Start-Watch @()
            # the walk must go south, or every try below misses the wreck
            $s = $P.Start
            Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1); g_localActor:SetAngles({x=0,y=0,z=3.1416})')
            Pause-Game 1.5
            $mW = New-Mark
            Send-Game companion '#AtTr.delay=nil; AtTr.on=true; AtTrTick(); System.ExecuteCommand("coop_test_key moveforward 1")'
            Pause-Game 1
            Send-Game companion '#AtTr.on=false; System.ExecuteCommand("coop_test_key moveforward 0")'
            $r = @(Find-Log companion $rx $mW -All)
            Require ($r.Count -ge 5) "the per-frame trace runs on its own game"
            $dy = [double]$r[0].Match.Groups[3].Value - [double]$r[-1].Match.Groups[3].Value
            Require ($dy -ge 1) ("the walk goes south ({0:N1} m in about 1 s, {1} frames)" -f $dy, $r.Count)
        }
        Step "walking, hit, crouch" {
            $n = 0; $valid = 0; $thruKey = 0; $thruNo = 0; $tryKey = 0; $tryNo = 0
            $s = $P.Start; $a = $P.Park
            foreach ($rep in 1..$P.Reps) { foreach ($way in $P.Ways) { foreach ($delay in $P.Delays) { foreach ($key in @($true, $false)) {
                $n++
                Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); v:SetWorldPos({x=' + $a[0] + ',y=' + $a[1] + ',z=' + $a[2] + '}); v:AwakePhysics(1)')
                Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '}); e:AwakePhysics(1); g_localActor:SetAngles({x=0,y=0,z=3.1416}); pcall(function() e.actor:SetNanoSuitEnergy(0) end)')
                Pause-Game 1.5
                $mA = New-Mark
                Send-Game companion ('#AtTr.on=true; AtTr.touch=nil; AtTr.done=false; AtTr.delay=' + $delay + '; AtTr.key=' + $(if ($key) { 'true' } else { 'false' }) + '; AtTrTick(); System.ExecuteCommand("coop_test_key moveforward 1")')
                Send-Game host ("#AtGo($way,$($P.Speed),$($P.Lean))")
                Pause-Game $P.Watch
                Send-Game companion '#AtTr.on=false; System.ExecuteCommand("coop_test_key moveforward 0"); System.ExecuteCommand("coop_test_key crouch 0")'
                $rows = @(Find-Log companion $rx $mA -All)
                $low = 999.0; $firstLow = $null; $prev = $null; $before = $null
                foreach ($row in $rows) {
                    $z = [double]$row.Match.Groups[4].Value
                    if ($z -lt $low) { $low = $z }
                    if (-not $firstLow -and $z -lt $P.Under) { $firstLow = $row; $before = $prev }
                    $prev = $row
                }
                $hits = @(Find-Log host '^\[CHK\] coll by (.*) hit=([\d.]+)' $mA -All)
                $hitText = (@($hits | ForEach-Object { $_.Match.Groups[2].Value }) -join ' ')
                $w = @(Get-Watch $mA)
                $headLow = if ($w.Count) { ($w | Measure-Object Head -Minimum).Minimum } else { 9 }
                $ok = $hits.Count -gt 0 -and (-not $key -or $headLow -lt 1.25)
                if ($ok) { $valid++ }
                if ($key) { $tryKey++ } else { $tryNo++ }
                if ($firstLow) { if ($key) { $thruKey++ } else { $thruNo++ } }
                Check $true ("try {0} way {1} delay {2} key {3}: lowest own z {4:N2}, {5} frames, hits [{6}], host head min {7}, valid {8}" -f $n, $way, $delay, $key, $low, $rows.Count, $hitText, $headLow, $ok)
                if ($firstLow) {
                    Check $true ("  THROUGH, frame before: " + $(if ($before) { $before.Text } else { '-' }))
                    Check $true ("  THROUGH, first low frame: " + $firstLow.Text)
                }
            } } } }
            Stop-Watch
            Send-Game host 'coop_debug_physdump ""'
            Check ($valid -ge $P.MinValid) ("{0} of {1} tries valid (a real collision, and a real crouch in the key tries)" -f $valid, $n)
            Check $true ("under z {0}: with the crouch {1} of {2}, without {3} of {4}" -f $P.Under, $thruKey, $tryKey, $thruNo, $tryNo)
        }
        $s = $P.Start
        Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $s[0] + ',y=' + $s[1] + ',z=' + $s[2] + '})')
        Send-Game companion "coop_agent 1"
        Pause-Game 1
        Send-Agent "fire on" | Out-Null
    }
}
