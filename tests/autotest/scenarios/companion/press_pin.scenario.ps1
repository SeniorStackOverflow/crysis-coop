# One run of fence-revive in about eleven (261031-104416): after the vault it pressed east
# on the line of the harbour's rails for good, 8 m from the downed host, x fixed to a
# centimetre, its way "found" each time and nothing in the way of anything it looks with; a
# walk to a downed teammate is never put next to him, and a step along what is in the way
# came only with no way. What holds the body there was not found (eight walks at a shallow
# angle onto the rails did not show it), so here the press is made by the test: its own game
# holds its x, as seen in that run, until it left the line to the side.
# (A jump does nothing under that hold: setting the position each frame takes the ground
# from under it. Its line in the log is what can be checked of it.)
# Expected before: it presses on, no jump, no step, he stays down: FAIL.
# Fixed: "presses on: a jump", then "a step aside", off the line, revived.
@{
    Name = "companion-press-pin"
    Tags = @("companion", "movement", "revive", "regress")
    SummaryRu = "Компаньон упёрся в невидимое на пути к упавшему хосту: подпрыгивает, отходит в сторону, поднимает его"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ From = @(2402.0, 3037.2); Body = @(2413.4, 3037.3); Within = 40 }
    Body = {
        param($P)
        Step "placed, the others gone" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2405,y=3030,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            Send-Game companion '#function AtPin() if not AtP or not AtP.on then return end local me=System.GetEntity(g_localActorId); local p=me:GetWorldPos(); if math.abs(p.y-AtP.y)>0.3 then AtP.on=false; System.LogAlways(string.format("[CHK] pin: off the line at %.1f %.1f",p.x,p.y)); return end me:SetWorldPos({x=AtP.x,y=p.y,z=p.z}); Script.SetTimer(10,AtPin) end'
            Pause-Game 1
            $c = $P.From; $b = $P.Body
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $b[0] + ',' + $b[1] + '),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0})')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            Pause-Game 1
            Send-Agent "hold" | Out-Null
            Pause-Game 3
            $mP = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] placed at %.1f %.1f, %.1f m from the host",p.x,p.y,c:GetDistance(g_localActorId)))'
            $at = Wait-Log host '^\[CHK\] placed at (-?[\d.]+) (-?[\d.]+), ([\d.]+) m' 10 $mP
            Require ($at -and [double]$at.Match.Groups[3].Value -gt 4.0) ($(if ($at) { $at.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
        Step "the host down, its x held" {
            $script:m = New-Mark
            Send-Game companion '#local p=System.GetEntity(g_localActorId):GetWorldPos(); AtP={on=true,x=p.x,y=p.y,z=p.z}; System.LogAlways(string.format("[CHK] pin on at %.1f %.1f %.1f",p.x,p.y,p.z)); AtPin()'
            Send-Agent "free" | Out-Null
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 1
            Send-Game host "coop_god 1"
            $off = Wait-Log companion '^\[CHK\] pin: off the line' $P.Within $script:m
            Send-Game companion '#if AtP then AtP.on=false end'
            $up = Wait-Log host 'revived Nomad|Nomad is up again' 15 $script:m
            $jump = Find-Log companion 'presses on at .*a jump' $script:m
            $step = Find-Log companion 'presses on at .*a step aside' $script:m
            Check ($null -ne $jump) ($(if ($jump) { $jump.Text -replace '^\[CoopAgent\] ', '' } else { "no 'presses on: a jump'" }))
            Check ($null -ne $step) ($(if ($step) { $step.Text -replace '^\[CoopAgent\] ', '' } else { "no 'presses on: a step aside'" }))
            Check ($null -ne $off) ($(if ($off) { $off.Text -replace '^\[CHK\] pin: ', '' } else { 'stayed on the line' }))
            Check ($null -ne $up) "it revived him"
        }
        Send-Agent "fire on" | Out-Null
    }
}
