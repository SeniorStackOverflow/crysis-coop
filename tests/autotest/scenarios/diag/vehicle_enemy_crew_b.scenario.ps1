# The user's game of 2026-11-03 (Mine): the host got into camp_apc's back seat while its enemy driver
# (camp_apc_driver) sat in it. Single player lets nobody into a vehicle with a hostile crew. Here, a new
# game of Mine: the host next to camp_apc with its driver; what the vehicle's own check, the game rules
# and the AI say about its crew. Expected: with its enemy driver in it the host cannot get in (the game rules say 0,
# the use key does nothing); the driver dead, the empty APC can be used. Before the fix the use key put him in backseat1.
@{
    Name = "vehicle-enemy-crew"
    Tags = @("vehicle", "regress")
    SummaryRu = "Во вражеский БТР camp_apc с живым водителем-врагом хосту не сесть (как в одиночной игре, игра 03.11); водитель убит - садится"
    Session = @{ Fixture = "new:mine"; Companion = $false; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "camp_apc" }
    Body = {
        param($P)
        Send-Game host '#function AtVSeats(v) local s=""; for i,seat in pairs(v.Seats or {}) do local pid=seat:GetPassengerId(); local p=pid and System.GetEntity(pid); local h="-"; if p and AI and AI.Hostile then local ok,r=pcall(AI.Hostile,pid,g_localActorId); h=tostring(ok and r) end; s=s..string.format(" [%s %s sp=%s hostile=%s hp=%s]", tostring(i), p and p:GetName() or "-", p and p.Properties and tostring(p.Properties.species) or "-", h, p and p.actor and tostring(p.actor:GetHealth()) or "-") end; return s end'
        Send-Game host '#function AtVProbe(tag,name) local v=System.GetEntityByName(name); if not v then System.LogAlways("[CHK] "..tag..": no vehicle") return end; local vh="-"; if AI and AI.Hostile then local ok,r=pcall(AI.Hostile,v.id,g_localActorId); vh=tostring(ok and r) end; local u1=v:IsUsable(g_localActor); local u2=g_gameRules:IsUsable(g_localActorId, v.id); System.LogAlways(string.format("[CHK] %s: %s %.1f m: vehicle IsUsable=%s rules IsUsable=%s vehicle AI hostile=%s seats:%s", tag, v:GetName(), v:GetDistance(g_localActorId), tostring(u1), tostring(u2), vh, AtVSeats(v))) end'
        $probe = '#AtVProbe("TAG","' + $P.Vehicle + '")'
        Step "the host by camp_apc and its driver" {
            Pause-Game 10
            $m = New-Mark
            Send-Game host $probe.Replace("TAG", "far")
            $far = Wait-Log host '^\[CHK\] far: .*' 10 $m
            Check $true $(if ($far) { $far.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Game host '#local v=System.GetEntityByName("camp_apc"); local p=v:GetWorldPos(); local r=v:GetDirectionVector(0); local q={x=p.x+r.x*3.0,y=p.y+r.y*3.0,z=p.z}; q.z=System.GetTerrainElevation(q)+0.3; g_gameRules.game:MovePlayer(g_localActorId,q,{x=0,y=0,z=0}); System.LogAlways(string.format("[CHK] host put at %.1f %.1f %.1f",q.x,q.y,q.z))'
            Pause-Game 3
            $mD = New-Mark
            Send-Game host '#local v=System.GetEntityByName("camp_apc"); local d=System.GetEntityByName("camp_apc_driver"); local wasHidden=v:IsHidden(); if wasHidden then v:Hide(0) end; local dh="-"; local ok="-"; if d then dh=tostring(d:IsHidden()); if d:IsHidden() then d:Event_Enable() end; ok=tostring(v:EnterVehicle(d.id,1,false)) end; System.LogAlways("[CHK] apc hidden "..tostring(wasHidden).." now "..tostring(v:IsHidden())..", driver hidden "..dh..", driver in: "..ok)'
            $dr = Wait-Log host '^\[CHK\] apc hidden .*' 10 $mD
            Check $true $(if ($dr) { $dr.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Pause-Game 3
            $m2 = New-Mark
            Send-Game host $probe.Replace("TAG", "beside")
            $b = Wait-Log host '^\[CHK\] beside: .*' 10 $m2
            Check $true $(if ($b) { $b.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Pause-Game 8
            $m3 = New-Mark
            Send-Game host $probe.Replace("TAG", "later")
            $l = Wait-Log host '^\[CHK\] later: .*' 10 $m3
            Check $true $(if ($l) { $l.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Game host '#local v=System.GetEntityByName("camp_apc"); local p=v:GetWorldPos(); local h=System.GetEntity(g_localActorId):GetWorldPos(); System.ExecuteCommand(string.format("coop_test_view %.3f -0.2", math.atan2(-(p.x-h.x), p.y-h.y)))'
            Pause-Game 1
            $m4 = New-Mark
            Send-Game host "coop_test_key use 1"
            Pause-Game 0.2
            Send-Game host "coop_test_key use 0"
            Pause-Game 2
            $in = Find-Log host '^\[CoopVeh\] Nomad entered vehicle .*' $m4
            Check $true ("the use key: " + $(if ($in) { $in.Text } else { 'did not get in' }))
            Check ($l -and $l.Text -match 'rules IsUsable=0 ') "the game rules: not usable with its enemy driver in it"
            Check ($null -eq $in) "the use key does not put him into it"
            if ($in) { Send-Game host '#local v=System.GetEntityByName("camp_apc"); v.vehicle:ExitVehicle(g_localActorId)'; Pause-Game 2 }
            $mK = New-Mark
            Send-Game host '#local d=System.GetEntityByName("camp_apc_driver"); if d then g_gameRules:CreateHit(d.id,g_localActorId,g_localActorId,90000,nil,nil,nil,"bullet") end; System.LogAlways("[CHK] the driver shot")'
            Pause-Game 3
            $mE = New-Mark
            Send-Game host $probe.Replace("TAG", "no driver")
            $e = Wait-Log host '^\[CHK\] no driver: .*' 10 $mE
            Check $true $(if ($e) { $e.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Check ($e -and $e.Text -notmatch 'rules IsUsable=0 ') "the driver dead: usable again"
            $alerts = @(Find-Log host '^\[CoopAIAlert\] camp_apc.*' $m -All | Select-Object -Last 2 | ForEach-Object { $_.Text })
            Check $true ("its alert: " + ($alerts -join ' | '))
        }
    }
}
