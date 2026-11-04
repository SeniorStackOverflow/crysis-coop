# The goal of 2026-10-25: the companion uses C4 on vehicles. Here
# (checkpoint harbor_03, the AA gun AAA_2 of Objective_91, nobody else
# about): the companion has C4 and no LAW (one it had is taken away), the
# host 40 m from the gun. Expected: it walks up to the gun, plants a charge, goes
# 17 m and more away, sets it off with the detonator; the gun and the
# objective are done. The charge sticks where it looks (Plant.cpp: the
# first-person helper is at the world's origin in its game, the eyes are
# used).
@{
    Name = "companion-c4-objective"
    Tags = @("companion", "explosives", "objectives")
    SummaryRu = "Компаньон с C4 подходит к зенитке из задания, закладывает заряд, отходит и подрывает (Harbor, AAA_2)"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Target = "AAA_2"; At = @(2285.3, 2924.1); Range = 40; From = 4; Wait = 150 }
    Body = {
        param($P)
        # (the AA gun AAA_2 at the start of the third AA objective: everybody
        # within 400 m shot, so only the objective makes it a target; a spot
        # about $P.Range m from it with a clear view of it past the ground and
        # what stands (not the bodies lying about), the host and the
        # companion there)
        function Set-Stage($P) {
            Send-Game host "coop_god 1"
            Pause-Game 8
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=' + $P.At[0] + ',y=' + $P.At[1] + ',z=102},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Game host '#AtH={}; function AtH.g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})} end'
            Send-Game host '#function AtH.clear(s,t,id) local a={x=s.x,y=s.y,z=s.z+1.6}; return Physics.RayWorldIntersection(a,{x=t.x-a.x,y=t.y-a.y,z=t.z-a.z},1,ent_terrain+ent_static,id,nil,g_HitTable)==0 end'
            Send-Game host '#function AtH.spot(name,r,from) local v=System.GetEntityByName(name); local p=v:GetWorldPos(); local t={x=p.x,y=p.y,z=p.z+1.5}; for _,rr in ipairs({r,r-6,r+6,r-12}) do for i=0,15 do local a=(from+i)*math.pi/8; local s=AtH.g(p.x+rr*math.cos(a),p.y+rr*math.sin(a)); if s.z>p.z-2 and s.z<p.z+6 and AtH.clear(s,t,v.id) then return s end end end end'
            $mS = New-Mark
            Send-Game host ('#local s=AtH.spot("' + $P.Target + '",' + $P.Range + ',' + $P.From + '); if s then System.LogAlways(string.format("[CHK] spot %.1f %.1f %.1f",s.x,s.y,s.z)) else System.LogAlways("[CHK] spot none") end')
            $sp = Wait-Log host '^\[CHK\] spot (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)$' 10 $mS
            # (the search found none now and then, the same game: the spot it
            # found the other times then)
            $script:spot = if ($sp) { @([double]$sp.Match.Groups[1].Value, [double]$sp.Match.Groups[2].Value, [double]$sp.Match.Groups[3].Value) } else { @(2257.0, 2952.4, 102.0) }
            Check $true ("the spot: " + ($script:spot -join ' ') + $(if ($sp) { "" } else { " (the search found none: the known one)" }))
        }
        function Set-Places($HostAt, $CompanionAt) {
            $mP = New-Mark
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($HostAt[0]),y=$($HostAt[1]),z=$($HostAt[2] + 0.5)},{x=0,y=0,z=0}); local c=System.GetEntityByName(""Companion""); g_gameRules.game:MovePlayer(c.id,{x=$($CompanionAt[0]),y=$($CompanionAt[1]),z=$($CompanionAt[2] + 0.5)},{x=0,y=0,z=0}); System.LogAlways(""[CHK] placed"")")
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mP)) "the host and the companion placed"
            # (and the host a step again a moment later: once the companion's game
            # kept him where he stood before the jump, 450 m off, for the whole test)
            Pause-Game 1.5
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($HostAt[0] + 0.3),y=$($HostAt[1]),z=$($HostAt[2] + 0.5)},{x=0,y=0,z=0})")
        }
        function Get-Arms {
            $mA = New-Mark
            Send-Game companion "coop_test_arms"
            $a = Wait-Log companion '\[CoopTest\] arms: LAW (\d) \((\d+) rockets\), C4 (\d) \((\d+) charges\), detonator (\d)' 10 $mA
            if ($a) { Check $true ($a.Text -replace '^.*\[CoopTest\] ', '') }
            return $a
        }
        Step "the AA gun, the host 40 m from it, C4 and no LAW for the companion" {
            Set-Stage $P
            $mG = New-Mark
            Send-Game host "coop_test_give Companion C4"
            [void](Wait-Log host '\[CoopTest\] Companion given a C4' 10 $mG)
            Send-Game host "coop_test_ammo Companion c4explosive 2"
            # (a LAW of its from the host's loadout: taken away, C4 is what is tested)
            Send-Game host "coop_test_take Companion LAW"
            Pause-Game 3
            $a = Get-Arms
            Require ($a -and [int]$a.Match.Groups[4].Value -ge 1) "the companion has C4"
            Check $true ("its LAW: " + $(if ($a -and [int]$a.Match.Groups[1].Value -eq 0) { "taken away" } else { "still there (told to use C4 below)" }))
            $c = @(($script:spot[0] + 2), ($script:spot[1] + 1.5), $script:spot[2])
            $script:mGo = New-Mark
            Set-Places $script:spot $c
            # (C4 it is: told so, whatever else it carries)
            [void](Send-Agent "c4 AAA_2")
        }
        Step "the companion plants C4 on the AA gun and sets it off from far enough" {
            $m = $script:mGo
            $done = Wait-Log host 'Harbor\.Objective_91 -> completed' $P.Wait $m
            $plant = Find-Log companion 'planted C4 on AAA_2' $m
            $set = Find-Log companion 'sets off the C4 on AAA_2 \((\d+) m off\)' $m
            $boom = @(Find-Log host "Companion's c4explosive goes off at" $m -All)
            $gone = Wait-Log companion 'AAA_2 is destroyed: C4' 15 $m
            Check ($null -ne $plant) ("it planted C4 on the gun" + $(if ($plant) { ": " + ($plant.Text -replace '^.*\] ', '') } else { "" }))
            Check ($set -and [int]$set.Match.Groups[1].Value -ge 15) ("set off from 15 m and more" + $(if ($set) { ": " + ($set.Text -replace '^.*\] ', '') } else { " (no line)" }))
            Check ($boom.Count -ge 1) ("the charge went off on the server ($($boom.Count))")
            Check ($null -ne $gone) "the AA gun destroyed by its C4"
            Check ($null -ne $done) "Objective_91 completed"
            $hurt = @(Find-Log host 'DAMAGE player Companion by Companion' $m -All)
            Check ($hurt.Count -eq 0) ("not hurt by its own charge ($($hurt.Count))")
        }
    }
}
