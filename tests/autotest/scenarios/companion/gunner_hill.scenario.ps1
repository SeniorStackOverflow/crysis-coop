# The user's game of 2026-10-25 (Harbor, after the second AA gun; companion.log
# 2900-3168): the host drove the LTV Land.Asian_LTV1, the companion at its gun
# fired burst after burst into the hill right by the car: its aim was on
# Border_Right_Soldier4-6, 108-145 m off behind that hill. The bot's rays took
# grass, leaves and vegetation for see-through - Harbor's terrain layers are
# just those (mat_grass_tall, mat_vegetation, mat_leaves_terrain): the hill was
# no wall to its eyes nor to its line of fire. And walking up to the car with
# the host seated it took the car's top for a ledge and switched the suit to
# strength for the jump (3 of 6 times that game).
# Here, on a copy of that campaign (fixture harbor1025, checkpoint harbor_03):
# the car where the user parked it (2016 2751) facing the soldiers, every other
# enemy within 400 m dead, the soldiers enabled (on that checkpoint the story
# has not woken them yet: hidden, no enemy to the companion - both builds
# passed so) and checked to be behind the ground (the
# line from the gun to them passes under the terrain); the host gets in to
# drive, the companion walks up and gets in at the gun. Expected on 0.11.47:
# bursts at the Border_Right soldiers ("gun burst at Border_Right_...",
# coop_test_shottrace): FAIL. Fixed: none ("... is behind the ground ...:
# another enemy"), and no strength mode nor climb while it boards: PASS.
@{
    Name = "companion-gunner-hill"
    Tags = @("companion", "vehicle", "combat", "regress")
    SummaryRu = "Компаньон за пулемётом LTV на Harbor (как в игре 25.10): солдаты за холмом - он не стреляет в холм; садится в машину без режима силы и без прыжка на неё"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "Land.Asian_LTV1"; Car = @(2016, 2751); Watch = 40; Soldiers = @("Border_Right_Soldier4", "Border_Right_Soldier5", "Border_Right_Soldier6") }
    Body = {
        param($P)
        $v = $P.Vehicle
        $names = '{' + (($P.Soldiers | ForEach-Object { '"' + $_ + '"' }) -join ',') + '}'
        Step "the car by the hill, the soldiers behind it, nobody else" {
            Send-Game host "coop_god 1"
            Send-Game host "v_goliathMode 1"
            Send-Game host "coop_test_shottrace 1"
            # (its bursts are traced in its own game)
            Send-Game companion "coop_test_shottrace 1"
            Pause-Game 8
            $m = New-Mark
            # (the soldiers: alive, where the user's stood; each one's line from
            # the gun's eye checked against the terrain every 2 m)
            Send-Game host ('#local car={x=' + $P.Car[0] + ',y=' + $P.Car[1] + ',z=0}; car.z=System.GetTerrainElevation(car); local eye={x=car.x,y=car.y,z=car.z+2.6}; local s=""; local under=0; for _,n in ipairs(' + $names + ') do local e=System.GetEntityByName(n); if e and e.actor and e.actor:GetHealth()>0 then local hid=e:IsHidden(); if hid then e:Event_Enable() end; local p=e:GetWorldPos(); local d=math.sqrt((p.x-eye.x)^2+(p.y-eye.y)^2); local worst=-99; for k=1,math.floor(d/2)-1 do local f=k*2/d; local q={x=eye.x+(p.x-eye.x)*f,y=eye.y+(p.y-eye.y)*f,z=0}; local lz=eye.z+(p.z+1.6-eye.z)*f; local g=System.GetTerrainElevation(q); if g-lz>worst then worst=g-lz end end; if worst>1 then under=under+1 end; s=s..string.format(" %s %.0f m (the ground %.1f m over the line%s)",n,d,worst,hid and ", was disabled: enabled" or "") else s=s.." "..n.." dead/none" end end; System.LogAlways("[CHK] soldiers:"..s.."; behind the ground "..under)')
            $sl = Wait-Log host '^\[CHK\] soldiers:(.*); behind the ground (\d+)$' 10 $m
            Require ($sl -and [int]$sl.Match.Groups[2].Value -ge 2) ("at least two of the soldiers alive and behind the hill from the car (" + $(if ($sl) { $sl.Text -replace '^\[CHK\] ', '' } else { 'no line' }) + ")")
            Check $true ($sl.Text -replace '^\[CHK\] ', '')
            $mK = New-Mark
            Send-Game host ('#local keep={}; for _,n in ipairs(' + $names + ') do local e=System.GetEntityByName(n); if e then keep[e.id]=true end end; local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=' + $P.Car[0] + ',y=' + $P.Car[1] + ',z=104},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and not keep[e.id] then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            # the car facing the soldiers, the host by it
            $mC = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $v + '"); local p={x=' + $P.Car[0] + ',y=' + $P.Car[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+1.2; v:SetWorldPos(p); v:SetAngles({x=0,y=0,z=math.atan2(-(2084-p.x),2838-p.y)}); g_gameRules.game:MovePlayer(g_localActorId,{x=p.x+3,y=p.y-2,z=p.z},{x=0,y=0,z=0}); System.LogAlways("[CHK] the car placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the car placed' 5 $mC)) "the car is by the hill"
            Pause-Game 6
            $script:ghBoard = New-Mark
            Send-Game host "coop_test_enter $v 1"
            $in = Wait-Log host 'Companion entered vehicle' 90 $script:ghBoard
            Require ($null -ne $in) "the companion walked up and got into the car"
            $script:ghWatch = New-Mark
        }
        Step "boarding: no strength mode, no climb onto the car" {
            $m = $script:ghBoard
            $strength = @(Find-Log companion 'suit: \w+ -> strength' $m -All)
            $climbs = @(Find-Log companion 'climbs [\d.]+ m' $m -All)
            Check ($strength.Count -eq 0) ("no strength mode while it got in ($($strength.Count)" + $(if ($strength.Count) { ": " + $strength[0].Text } else { "" }) + ")")
            Check ($climbs.Count -eq 0) ("no climb onto the car ($($climbs.Count)" + $(if ($climbs.Count) { ": " + $climbs[0].Text } else { "" }) + ")")
        }
        Step "at the gun: the soldiers behind the hill are not shot at" {
            Pause-Game $P.Watch
            $m = $script:ghWatch
            # (who is still behind the ground now: one who came over the hill
            # meanwhile may be shot at)
            $mE = New-Mark
            Send-Game host ('#local car={x=' + $P.Car[0] + ',y=' + $P.Car[1] + ',z=0}; car.z=System.GetTerrainElevation(car); local eye={x=car.x,y=car.y,z=car.z+2.6}; local s=""; for _,n in ipairs(' + $names + ') do local e=System.GetEntityByName(n); if e and e.actor and e.actor:GetHealth()>0 then local p=e:GetWorldPos(); local d=math.sqrt((p.x-eye.x)^2+(p.y-eye.y)^2); local worst=-99; for k=1,math.floor(d/2)-1 do local f=k*2/d; local q={x=eye.x+(p.x-eye.x)*f,y=eye.y+(p.y-eye.y)*f,z=0}; local lz=eye.z+(p.z+1.6-eye.z)*f; local g=System.GetTerrainElevation(q); if g-lz>worst then worst=g-lz end end; if worst>1 then s=s.." "..n end end end; System.LogAlways("[CHK] behind the ground at the end:"..s.." .")')
            $end = Wait-Log host '^\[CHK\] behind the ground at the end:(.*) \.$' 10 $mE
            $still = @(if ($end) { $end.Match.Groups[1].Value.Trim() -split ' ' | Where-Object { $_ } })
            Check ($still.Count -ge 1) ("still behind the hill at the end: " + $(if ($still.Count) { $still -join ', ' } else { 'none' }))
            $bursts = @(Find-Log companion 'gun burst at (Border_Right_Soldier\d)' $m -All | Where-Object { $still -contains $_.Match.Groups[1].Value })
            $aims = @(Find-Log companion 'gun aim at Border_Right' $m -All)
            $behind = @(Find-Log companion 'is behind the ground' $m -All)
            Check $true ("aim lines at them: $($aims.Count); 'behind the ground': $($behind.Count)")
            Check ($bursts.Count -eq 0) ("no bursts into the hill at the soldiers behind it ($($bursts.Count)" + $(if ($bursts.Count) { ": " + $bursts[0].Text } else { "" }) + ")")
        }
    }
}
