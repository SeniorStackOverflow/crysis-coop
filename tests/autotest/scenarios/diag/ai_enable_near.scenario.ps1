# companion-cover-farm-house had no fight in any run up to 2026-10-26 03:12
# (0 [CoopAIAlert], the soldiers' [CoopAIPos] never changed, the companion
# never shot). Not a server AI bug:
# 1. Farm_3/6/8/10 are HIDDEN by the level at that point of a new game: entity
#    inactive, AI disabled, no physics (the level's flow graph switches them on
#    later: Event_Enable = Hide(0)). SetWorldPos moves a hidden soldier and
#    leaves it hidden; the companion fights only shown soldiers the server
#    marks hostile. The scenario switches them on since 03:12.
# 2. Switched on with the players already there they are fully on - AI and
#    proxy enabled, CryAction updates them (coop_test_watch: go update=1
#    visible=1 distant=0) - and simply idle (Job_StandIdle): they look where the
#    level points them (Farm_3/6 south-west, Farm_8 north, Farm_10 north-north-
#    east) with an 80 degree view cone (FOVPrimary). A companion holding still
#    makes no sound. On the spots below only Farm_6 has it in its cone (37
#    degrees off, 31 m); it takes it as its target and the others follow.
#    With Farm_6 on another spot (49 degrees off) none of the four noticed it in
#    26 s, nor after the host went away and came back (runs 261026-110454 b2,
#    261026-111433). The runs that switched them on before the players were
#    put there alerted every time: they heard the companion land and walk.
#    Four runs at 02:48-03:05 switched them on after the "free" companion had
#    walked behind the farm house: nothing to see or hear.
@{
    Name = "ai-enable-near"
    Tags = @("diag", "ai")
    SummaryRu = "Солдаты, перенесённые SetWorldPos, остаются скрытыми (уровень их ещё не включил); включённые рядом с игроками работают полностью, и тот, кто смотрит на компаньона, его видит"
    Session = @{ Fixture = "new:rescue"; Companion = $true }
    # (the order gives the spots y 2088, 2094, 2100, 2106: Farm_6 on 2100 faces the companion)
    Params = @{ Foes = @("Farm_10", "Farm_3", "Farm_6", "Farm_8"); Facing = "Farm_6"; Wait = 24 }
    Body = {
        param($P)
        $foeList = ($P.Foes | ForEach-Object { '"' + $_ + '"' }) -join ","
        function Get-State([string]$tag) {
            $m = New-Mark
            Send-Game host "#AtS.dump(""$tag"")"
            $l = Wait-Log host ('^\[CHK\] state ' + [regex]::Escape($tag) + ':') 5 $m
            Check $true $(if ($l) { $l.Text -replace '^\[CHK\] ', '' } else { "no state line ($tag)" })
            return $l
        }
        Step "the soldiers placed with SetWorldPos, the players at the farm" {
            Send-Game host "coop_god 1"
            # ([CoopWatch] every second: AI, proxy, behaviour, how CryAction updates them)
            Send-Game host ('coop_test_watch "' + ($P.Foes -join ',') + '"')
            Pause-Game 5
            Send-Game host ('#local keep={}; for _,n in ipairs({' + $foeList + '}) do local e=System.GetEntityByName(n); if e then keep[e.id]=true end end; local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=1185,y=2097,z=244},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and not keep[e.id] then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            # (hidden, entity active, AI enabled, hostile to the host, attention target)
            Send-Game host ('#AtS={names={' + $foeList + '}}; function AtS.dump(tag) local s=""; for _,n in ipairs(AtS.names) do local e=System.GetEntityByName(n); if e then local p=e:GetWorldPos(); local ok,en=pcall(AI.IsEnabled,e.id); local okh,h=pcall(AI.Hostile,e.id,g_localActorId); local okt,t=pcall(AI.GetAttentionTargetEntity,e.id); s=s..string.format(" %s=(%.2f,%.2f,%.2f) hid=%s act=%s ai=%s hostile=%s tgt=%s hp=%d",n,p.x,p.y,p.z,tostring(e:IsHidden()),tostring(e:IsActive()),tostring(ok and en),tostring(okh and h),(okt and type(t)=="table" and t.GetName and t:GetName()) or "-",e.actor:GetHealth()) end end System.LogAlways("[CHK] state "..tag..":"..s) end')
            Send-Game host '#AtF={c={x=1183.5,y=2096.5}}; AtF.c.z=System.GetTerrainElevation({x=AtF.c.x,y=AtF.c.y,z=0})+1.6; function AtF.sees(p) local a={x=p.x,y=p.y,z=p.z+1.4}; return Physics.RayWorldIntersection(a,{x=AtF.c.x-a.x,y=AtF.c.y-a.y,z=AtF.c.z-a.z},1,ent_terrain+ent_static,nil,nil,g_HitTable)==0 end'
            # (the spots of companion-cover-farm-house)
            Send-Game host ('#local ys={2088,2094,2100,2106}; local n,seen=0,0; for i,nm in ipairs({' + $foeList + '}) do local e=System.GetEntityByName(nm); if e and e.actor:GetHealth()>0 then local best=nil; for _,x in ipairs({1214,1210,1206,1202,1218,1198}) do for _,dy in ipairs({0,-2,2,-4,4}) do local t={x=x,y=ys[i]+dy,z=0}; t.z=System.GetTerrainElevation(t); if not best and AtF.sees(t) then best=t end end end; if best then seen=seen+1 else best={x=1214,y=ys[i],z=0}; best.z=System.GetTerrainElevation(best) end; best.z=best.z+0.3; e:SetWorldPos(best); n=n+1 end end; System.LogAlways("[CHK] foes placed: "..n.." ("..seen.." in sight of its start)")')
            $l = Get-State "placed"
            $hidden = if ($l) { ([regex]::Matches($l.Text, 'hid=true act=false ai=false')).Count } else { 0 }
            Check ($hidden -eq $P.Foes.Count) "after SetWorldPos $hidden of $($P.Foes.Count) still hidden by the level (entity and AI off)"
            Send-Game host '#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.5} end; g_gameRules.game:MovePlayer(g_localActorId,g(1168.3,2096.5),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(1183.5,2096.5),{x=0,y=0,z=0}); System.LogAlways("[CHK] players placed")'
            Send-Agent "fire off" | Out-Null
            Send-Agent "hold" | Out-Null
            Pause-Game 6
        }
        Step "switched on with the players there: fully on; the one facing the companion sees it" {
            $mL = New-Mark
            Send-Game host ('#local s=""; for _,nm in ipairs({' + $foeList + '}) do local e=System.GetEntityByName(nm); s=s.." "..nm.." hidden="..tostring(e:IsHidden()); if e:IsHidden() then e:Event_Enable() end end; System.LogAlways("[CHK] switched on:"..s)')
            Require ($null -ne (Wait-Log host '^\[CHK\] switched on:' 10 $mL)) "switched on"
            Pause-Game 2
            $l2 = Get-State "on +2 s"
            foreach ($n in $P.Foes) {
                $w = Find-Log host ('^\[CoopWatch\] ' + $n + ' .*') $mL -Last
                $on = $w -and $w.Text -match 'ai enabled=1 proxy=1 .*go update=1 visible=1 distant=0'
                Check $on $(if ($w) { "$n fully on: " + ($w.Text -replace '^\[CoopWatch\] ', '') } else { "no watch line for $n" })
            }
            Pause-Game $P.Wait
            $l = Get-State "on +$(2 + $P.Wait) s"
            $f = $P.Facing
            $rxSaw = [regex]::Escape($f) + '=\([^)]*\) hid=false act=true ai=true hostile=true tgt=Companion '
            $saw = ($l2 -and $l2.Text -match $rxSaw) -or ($l -and $l.Text -match $rxSaw)
            Check $saw "$f (the companion 37 degrees off its view, 31 m) has the companion as its target"
            foreach ($n in $P.Foes) {
                $c = Count-Log host ('^\[CoopAIAlert\] ' + $n + ' ') $mL
                Check ($c -gt 0) "$n on alert ($c alert lines in $(2 + $P.Wait) s)"
            }
            $t = Find-Log host '^\[CoopAI\] tick: .*' $mL -Last
            Check $true $(if ($t) { $t.Text } else { 'no tick line' })
        }
    }
}
