# The goal of 2026-10-25: the companion picks up a LAW and destroys a
# vehicle with it. Harbor puts LAWs and C4 by every AA gun; for AAA_2 at
# (2274, 3009), 86 m north of it. Here (checkpoint harbor_03, Objective_91,
# nobody else about): the companion carries no LAW and no C4 (taken away), the
# host stands 31 m from the weapons, 75 m from the gun (west of the warehouse:
# by its door soldiers come out). Expected: it goes for
# the LAW (or the C4) lying there, picks it up and destroys the gun; the
# objective completes. On 0.11.47: it never goes for them: FAIL.
@{
    Name = "companion-fetch-law"
    Tags = @("companion", "explosives", "objectives", "loot")
    SummaryRu = "Компаньон без гранатомёта сам подбирает лежащий рядом гранатомёт (или C4) и уничтожает зенитку из задания"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Target = "AAA_2"; At = @(2285.3, 2924.1); Range = 40; From = 4; HostAt = @(2250, 2990); Wait = 180 }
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
        Step "no LAW, no C4; the host by the weapons the level put there" {
            Set-Stage $P
            Send-Game host "coop_test_take Companion LAW"
            Send-Game host "coop_test_take Companion C4"
            Send-Game host "coop_test_ammo Companion c4explosive 0"
            Pause-Game 3
            $a = Get-Arms
            Require ($a -and [int]$a.Match.Groups[2].Value -eq 0 -and [int]$a.Match.Groups[4].Value -eq 0) "no rockets and no C4"
            $mZ = New-Mark
            Send-Game host ('#local p={x=' + $P.HostAt[0] + ',y=' + $P.HostAt[1] + ',z=0}; p.z=System.GetTerrainElevation(p); System.LogAlways(string.format("[CHK] host spot %.1f %.1f %.1f",p.x,p.y,p.z))')
            $hz = Wait-Log host '^\[CHK\] host spot (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mZ
            $h = @($P.HostAt[0], $P.HostAt[1], $(if ($hz) { [double]$hz.Match.Groups[3].Value } else { 104 }))
            $script:mGo = New-Mark
            Set-Places $h @(($h[0] + 2), ($h[1] - 1.5), $h[2])
        }
        Step "it picks up a LAW or C4 and destroys the gun" {
            $m = $script:mGo
            # (nobody else about: the soldiers the warehouse lets out when one of
            # them comes near are shot too, every 10 s)
            $done = $null
            for ($i = 0; $i -lt [int]($P.Wait / 10) -and -not $done; $i++) {
                $done = Wait-Log host 'Harbor\.Objective_91 -> completed' 10 $m
                if (-not $done) {
                    Send-Game host ('#for _,e in ipairs(System.GetEntitiesInSphere({x=' + $P.At[0] + ',y=' + $P.At[1] + ',z=102},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet") end end')
                }
            }
            $goes = Find-Log companion 'goes to pick up the (LAW|C4) \d+ m off, for AAA_2' $m
            $took = Find-Log companion 'picked up the (LAW|C4)' $m
            $gone = Wait-Log companion 'AAA_2 is destroyed: (the LAW|C4)' 15 $m
            Check ($null -ne $goes) ("it went for a LAW or C4 lying there" + $(if ($goes) { ": " + ($goes.Text -replace '^.*\] ', '') } else { "" }))
            Check ($null -ne $took) ("it picked it up" + $(if ($took) { ": " + ($took.Text -replace '^.*\] ', '') } else { "" }))
            Check ($null -ne $gone) ("the AA gun destroyed by it" + $(if ($gone) { ": " + ($gone.Text -replace '^.*\] ', '') } else { "" }))
            Check ($null -ne $done) "Objective_91 completed"
        }
    }
}
