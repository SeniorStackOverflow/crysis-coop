# The goal of 2026-10-25: "it should help with the objectives, kill what is
# to be killed, not only guard". An objective's marker on an enemy soldier
# (Fleet's Hunter is one; here the Harbor objective's marker is put on a
# soldier by the host's HUD, which every game gets): the soldier stands
# 60-70 m from the host behind a hill, out of sight, nobody else about.
# Expected: the companion reads him from its HUD as one to be killed, goes
# after him and kills him. On 0.11.47 it stays with the host (it only
# fights whom it sees): FAIL.
@{
    Name = "companion-objective-kill"
    Tags = @("companion", "objectives")
    SummaryRu = "Компаньон сам идёт за врагом, на котором маркер задания (за холмом, вне поля зрения), и убивает его"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Soldier = "Border_Right_Soldier4"; Toward = @(2016, 2751); Objective = "Harbor.Objective_91"; Wait = 120 }
    Body = {
        param($P)
        $s = $P.Soldier
        Step "a soldier behind a hill 60-70 m off, the objective's marker on him" {
            Send-Game host "coop_god 1"
            Pause-Game 8
            $mK = New-Mark
            Send-Game host ('#local keep=System.GetEntityByName("' + $s + '"); local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2050,y=2800,z=104},500) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and e~=keep then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; if keep:IsHidden() then keep:Event_Enable() end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            # (where the host stands: on the line from the soldier toward the
            # car's place, 50-75 m from him, the ground over the line between)
            Send-Game host '#AtK={}; function AtK.under(a,b) local d=math.sqrt((b.x-a.x)^2+(b.y-a.y)^2); local worst=-99; for k=1,math.floor(d/2)-1 do local f=k*2/d; local q={x=a.x+(b.x-a.x)*f,y=a.y+(b.y-a.y)*f,z=0}; local lz=a.z+(b.z-a.z)*f; local g=System.GetTerrainElevation(q); if g-lz>worst then worst=g-lz end end; return worst end'
            $mS = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $s + '"); local p=e:GetWorldPos(); local t={x=' + $P.Toward[0] + ',y=' + $P.Toward[1] + '}; local dx,dy=t.x-p.x,t.y-p.y; local l=math.sqrt(dx*dx+dy*dy); local out="none"; for _,dd in ipairs({60,55,65,50,70,75}) do local h={x=p.x+dx/l*dd,y=p.y+dy/l*dd,z=0}; h.z=System.GetTerrainElevation(h); local w=AtK.under({x=h.x,y=h.y,z=h.z+1.6},{x=p.x,y=p.y,z=p.z+1.4}); if w>1 then out=string.format("%.1f %.1f %.1f %.0f %.1f",h.x,h.y,h.z,dd,w); break end end; System.LogAlways("[CHK] host spot "..out)')
            $hs = Wait-Log host '^\[CHK\] host spot (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) (\d+) (-?[\d.]+)' 10 $mS
            Require ($null -ne $hs) "a place 50-75 m from the soldier with the hill between"
            $h = @([double]$hs.Match.Groups[1].Value, [double]$hs.Match.Groups[2].Value, [double]$hs.Match.Groups[3].Value)
            Check $true ("the host $($hs.Match.Groups[4].Value) m from him, the ground $($hs.Match.Groups[5].Value) m over the line")
            $mP = New-Mark
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($h[0]),y=$($h[1]),z=$($h[2] + 0.5)},{x=0,y=0,z=0}); local c=System.GetEntityByName(""Companion""); g_gameRules.game:MovePlayer(c.id,{x=$($h[0] + 2),y=$($h[1] - 1.5),z=$($h[2] + 0.5)},{x=0,y=0,z=0}); System.LogAlways(""[CHK] placed"")")
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mP)) "the host and the companion placed"
            Pause-Game 1.5
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($h[0] + 0.3),y=$($h[1]),z=$($h[2] + 0.5)},{x=0,y=0,z=0})")
            Pause-Game 4
            $script:mGo = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $s + '"); HUD.SetObjectiveStatus("' + $P.Objective + '",3,true); HUD.SetObjectiveEntity("' + $P.Objective + '",e.id); System.LogAlways("[CHK] the marker on him")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the marker on him' 5 $script:mGo)) "the objective's marker put on the soldier"
        }
        Step "the companion goes after him and kills him" {
            $m = $script:mGo
            $dead = Wait-Log host ('HIT ' + [regex]::Escape($s) + ' by Companion .*KILLED') $P.Wait $m
            $read = Find-Log companion ('objective ' + [regex]::Escape($P.Objective) + ': the enemy ' + [regex]::Escape($s) + ' is to be killed') $m
            $goes = Find-Log companion ('goes after ' + [regex]::Escape($s)) $m
            $other = Find-Log host ('HIT ' + [regex]::Escape($s) + ' by (?!Companion).*KILLED') $m
            Check ($null -ne $read) "it read him from its HUD as one to be killed"
            Check ($null -ne $goes) ("it went after him" + $(if ($goes) { ": " + ($goes.Text -replace '^.*\] ', '') } else { "" }))
            Check ($null -ne $dead) ("it killed him" + $(if ($dead) { ": " + ($dead.Text -replace '^.*\] ', '') } else { "" }) + $(if ($other) { " (killed by another: " + ($other.Text -replace '^.*\] ', '') + ")" } else { "" }))
        }
    }
}
