# The user, 2026-11-03: "a soldier shoots at it and it runs off to hide; when its health allows and there is
# nowhere to hide it should shoot back and kill him - it hides in the middle of the road and does not shoot".
# His game: from one soldier 16-17 m off at full health it cloaked off and fell back (health 187-199), lay
# down in the open and shot nobody. Here, new:rescue, the bridge road: one soldier on foot 17 m north of the
# companion, nobody else alive within 400 m, the host far off and unhurt. Expected: it shoots back and kills
# him, no fall back and no cloak from him at high health. The A side (open-duel-a, COOP_TEST_OLD_TACTICS=1)
# runs the old rules.
# (2026-11-04: the first three runs chose Bridge_1, and the players' placing set off the bridge convoy: he
# got in Bridge_Truck_1 as its driver, 2.6 km off, and never fought. Now the foe is a soldier on foot chosen
# after the placing (an enemy by the AI's say, one shown before a hidden one), and the duel starts only with
# him on foot within 25 m.)
@{
    Name = "open-duel-trace"
    Tags = @("diag")
    SummaryRu = "Диагностика линии огня: Один солдат стреляет по компаньону на открытой дороге (как в игре 03.11): компаньон отстреливается и убивает его, не убегает и не ложится"
    Session = @{ Fixture = "new:rescue"; Companion = $true; ReadyCommands = @("coop_god 2") }
    Params = @{ At = @(1737.0, 1960.0); Off = 17.0; Watch = 60 }
    Body = {
        param($P)
        $a = $P.At
        $pt = '{x=' + $a[0] + ',y=' + $a[1] + ',z=0}'
        Step "one soldier on foot 17 m off on the open road" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_god 2"
            Send-Agent "hold" | Out-Null
            # (a cvar the server syncs to its clients: set on the host)
            Send-Game host "coop_test_shottrace 1"
            Send-Game host '#function AtDuelKill(p,keep) local k=0; for _,e in ipairs(System.GetEntitiesInSphere(p,400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and e.id~=keep then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end return k end'
            Send-Game host '#function AtDuelPick(p) local best,bd,bh=nil,1e12,true; local n0,nv,nf,nh=0,0,0,0; for _,e in ipairs(System.GetEntitiesInSphere(p,3000) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then n0=n0+1; local n=string.lower(e:GetName()); if e.actor:GetLinkedVehicleId() then nv=nv+1 elseif string.find(n,"pilot") or string.find(n,"gunner") or string.find(n,"driver") or string.find(n,"heli") or not AI.Hostile(e.id,g_localActorId) then nf=nf+1 else local h=e:IsHidden() and true or false; if h then nh=nh+1 end; local q=e:GetWorldPos(); local d=(q.x-p.x)^2+(q.y-p.y)^2; if (bh and not h) or (h==bh and d<bd) then best,bd,bh=e,d,h end end end end; AtPickInfo=string.format("%d alive, %d in vehicles, %d left out, %d hidden",n0,nv,nf,nh); return best,math.sqrt(bd) end'
            $mK = New-Mark
            Send-Game host ('#System.LogAlways("[CHK] shot within 400 m: "..AtDuelKill(' + $pt + ',0))')
            $k = Wait-Log host '^\[CHK\] shot within 400 m: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Pause-Game 2
            $mQ = New-Mark
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local p={x=' + $a[0] + ',y=' + $a[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.3; g_gameRules.game:MovePlayer(c.id,p,{x=0,y=0,z=0}); local h={x=' + $a[0] + ',y=' + ($a[1] - 120) + ',z=0}; h.z=System.GetTerrainElevation(h)+0.3; g_gameRules.game:MovePlayer(g_localActorId,h,{x=0,y=0,z=0}); System.LogAlways("[CHK] placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mQ)) "the companion on the road, the host far off"
            Send-Game companion ('#local p={x=' + $a[0] + ',y=' + $a[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.3; System.GetEntity(g_localActorId):SetWorldPos(p)')
            Pause-Game 0.5
            Send-Agent ("goto " + $a[0] + " " + $a[1] + " 0") | Out-Null
            # (what the placing set off - a convoy boarding its trucks - happens first; then the foe)
            Pause-Game 3
            $mF = New-Mark
            Send-Game host ('#local e,d=AtDuelPick(' + $pt + '); AtFoe=e and e.id; local k=AtDuelKill(' + $pt + ',AtFoe or 0); System.LogAlways(string.format("[CHK] the foe %s, %.0f m off, others shot again: %d (%s)",e and e:GetName() or "-",d,k,AtPickInfo or "?"))')
            $f = Wait-Log host '^\[CHK\] the foe (\S+), (\d+) m off, others shot again: (\d+)' 10 $mF
            Require ($f -and $f.Match.Groups[1].Value -ne '-') ("a soldier on foot: " + $(if ($f) { $f.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
            $script:foe = $f.Match.Groups[1].Value
            # (the soldier last, 17 m north, on the ground: the fight starts now)
            $script:m = New-Mark
            Send-Game host ('#local e=System.GetEntity(AtFoe); local t={x=' + $a[0] + ',y=' + ($a[1] + $P.Off) + ',z=0}; t.z=System.GetTerrainElevation(t)+0.3; if e:IsHidden() then e:Event_Enable() end; e:SetWorldPos(t); local c=System.GetEntityByName("Companion"); local d={x=' + $a[0] + '-t.x,y=' + $a[1] + '-t.y,z=0}; e:SetDirectionVector(d); g_gameRules:CreateHit(e.id,c.id,c.id,1,nil,nil,nil,"bullet"); System.LogAlways("[CHK] the foe placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the foe placed' 5 $script:m)) "the soldier 17 m off"
            Pause-Game 2
            $mS = New-Mark
            Send-Game host '#local e=System.GetEntity(AtFoe); local c=System.GetEntityByName("Companion"); local p,q=e:GetWorldPos(),c:GetWorldPos(); System.LogAlways(string.format("[CHK] the foe on foot %s, %.1f m from it, health %d",tostring(not e.actor:GetLinkedVehicleId()),math.sqrt((p.x-q.x)^2+(p.y-q.y)^2),e.actor:GetHealth()))'
            $s = Wait-Log host '^\[CHK\] the foe on foot (\S+), ([\d.]+) m from it, health (-?\d+)' 5 $mS
            # (dead already: it shot him in the head in his first 2 s - the duel is over)
            Require ($s -and ([int]$s.Match.Groups[3].Value -le 0 -or ($s.Match.Groups[1].Value -eq 'true' -and [double]$s.Match.Groups[2].Value -lt 25))) ("the soldier on foot by it: " + $(if ($s) { $s.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
        Step "the duel" {
            $m = $script:m
            $foe = [regex]::Escape($script:foe)
            $kill = Wait-Log host ('^\[Coop\] HIT ' + $foe + ' by Companion .*KILLED') $P.Watch $m
            Pause-Game 2
            $hitsOn = Count-Log host ('^\[Coop\] DAMAGE player Companion by ' + $foe + ' ') $m
            $myHits = Count-Log host ('^\[Coop\] HIT ' + $foe + ' by Companion weapon=(?!Player)') $m
            $hurt = @(Find-Log companion '^\[CoopAgent\] hurt \(health (\d+), energy (\d+)\): (.*)' $m -All)
            $highHurt = @($hurt | Where-Object { [int]$_.Match.Groups[1].Value -ge 120 })
            $cloak = @(Find-Log companion '^\[CoopAgent\] cloaks: (hit in the open|to get away).*' $m -All)
            $tactics = @(Find-Log companion '^\[CoopAgent\] (tactics: .*|no cover close by: .*)' $m -All | Select-Object -First 4 | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            Check $true ("its hits on him {0}, his on it {1}; fall backs: {2}; cloaked off: {3}" -f $myHits, $hitsOn, $(if ($hurt.Count) { ($hurt | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' }) -join ' | ' } else { 'none' }), $cloak.Count)
            Check $true ("its tactics: " + $(if ($tactics.Count) { $tactics -join ' | ' } else { 'none logged' }))
            Require ($hitsOn -ge 1 -or $null -ne $kill) "the soldier fought it (his hits on it $hitsOn)"
            Check ($null -ne $kill) ("it killed him within $($P.Watch) s" + $(if ($kill) { ": " + ($kill.Text -replace '^\[Coop\] ', '') } else { "" }))
            Check ($highHurt.Count -eq 0) "no fall back from him at health 120 or more ($($highHurt.Count))"
            Check ($cloak.Count -eq 0) "no cloaking off from him ($($cloak.Count))"
            $traces = @(Find-Log companion '^\[CoopAgent\] (at \S+: nothing between them.*|on foot at .*|the gun''s line at .*)' $m -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            Check $true ("line traces: {0}: {1}" -f $traces.Count, $(if ($traces.Count) { ($traces | Select-Object -First 12) -join ' | ' } else { 'none' }))
            $noLine = Count-Log companion '^\[CoopAgent\] no line of fire at ' $m
            Check $true "no line of fire told: $noLine"
        }
    }
}
