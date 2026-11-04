# The goal of 2026-10-25: the companion uses the LAW, destroys vehicles with
# it and helps with the objectives, not only guards. In the user's Harbor
# game it carried a LAW and C4 from the host's loadout and never used them:
# it lay pinned at the AA guns ("no line of fire at AAA1_pilot") while the
# host blew them up. Here, on a copy of that campaign (checkpoint harbor_03:
# "Destroy the AAAs", the third one, AAA_2, marked by Objective_91): the
# companion is given a LAW, the host stands 40 m from the AA gun with
# nobody else about. Expected: the companion reads the objective from its
# HUD, fires the LAW at the AA gun and destroys it; the objective completes.
# On 0.11.47: nothing (it never takes the LAW out): FAIL.
@{
    Name = "companion-law-objective"
    Tags = @("companion", "explosives", "objectives")
    SummaryRu = "Компаньон с гранатомётом сам уничтожает зенитку из задания (Harbor, AAA_2): задание выполнено"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Target = "AAA_2"; At = @(2285.3, 2924.1); Range = 40; From = 4; Wait = 120 }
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
        Step "the AA gun, the host 40 m from it, a LAW for the companion" {
            Set-Stage $P
            $mG = New-Mark
            Send-Game host "coop_test_give Companion LAW"
            Check ($null -ne (Wait-Log host '\[CoopTest\] Companion given a LAW' 10 $mG)) "the LAW given"
            Pause-Game 3
            $a = Get-Arms
            Require ($a -and [int]$a.Match.Groups[2].Value -ge 1) "the companion has a LAW with rockets"
            $c = @(($script:spot[0] + 2), ($script:spot[1] + 1.5), $script:spot[2])
            $script:mGo = New-Mark
            Set-Places $script:spot $c
        }
        Step "the companion destroys the objective's AA gun with the LAW" {
            $m = $script:mGo
            $done = Wait-Log host 'Harbor\.Objective_91 -> completed' $P.Wait $m
            $obj = Find-Log companion 'objective Harbor\.Objective_91: the vehicle AAA_2 is to be destroyed'
            $fired = @(Find-Log companion 'fires the LAW at AAA_2 \(\d' $m -All)
            $rocket = @(Find-Log host "Companion's rocket goes off at" $m -All)
            $gone = Wait-Log companion 'AAA_2 is destroyed: the LAW' 15 $m
            Check ($null -ne $obj) "it read the objective's target from its HUD"
            Check ($fired.Count -ge 1) ("it fired the LAW at the AA gun ($($fired.Count))" + $(if ($fired.Count) { ": " + ($fired[0].Text -replace '^.*\] ', '') } else { "" }))
            Check ($rocket.Count -ge 1) ("its rocket went off on the server ($($rocket.Count))" + $(if ($rocket.Count) { ": " + ($rocket[0].Text -replace '^.*\] ', '') } else { "" }))
            Check ($null -ne $gone) "the AA gun destroyed by its LAW"
            Check ($null -ne $done) "Objective_91 completed"
        }
    }
}
