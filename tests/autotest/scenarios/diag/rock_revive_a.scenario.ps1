# The user's game of 2026-11-02 (fixture tank1102b = his campaign at Tank_14): the host went down up on the
# rise by Tank's AA gun AB2_AAA_02 at 2519 2601 219, the companion stood below the rock at 2508 2665 204.
# The host's navigation sent it in turns up a face of 45-68 degrees and round by the north; it got nowhere
# for over a minute. The host had come up round by the north. Here: the host walks that way round up to
# where he lay (the companion's game sees him walk it), the companion is put below the rock, the host goes
# down. Expected: the companion reaches him and revives him (the navigation leaves the face out, or it
# walks the host's own trail), facing its way. The A side (rock-revive-a) runs as before.
@{
    Name = "rock-revive-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: Хост упал наверху у скалы под зениткой Tank, компаньон внизу (как в игре пользователя 02.11): доходит обходом и поднимает его, идёт лицом вперёд"
    Session = @{ Fixture = "save:tank1102b"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Env = @{ COOP_TEST_OLD_MOVE = "1" } }
    Params = @{ Watch = 120 }
    Body = {
        param($P)
        $where = '#local c=System.GetEntityByName("Companion"); local n=System.GetEntityByName("Nomad"); local function f(e) if not e then return "-" end local p=e:GetWorldPos(); return string.format("%.0f %.0f %.0f hp %d", p.x, p.y, p.z, e.actor:GetHealth()) end; local d=(c and n) and math.floor(c:GetDistance(n.id)) or -1; System.LogAlways("[CHK] TAG: companion "..f(c).." host "..f(n).." apart "..d.." m")'
        $face = '#AtF={n=0}; function AtFTick() local e=System.GetEntity(g_localActorId); if e then local p=e:GetWorldPos(); local f=e:GetDirectionVector(1); if AtF.last then local dx,dy=p.x-AtF.last.x,p.y-AtF.last.y; local mv=math.sqrt(dx*dx+dy*dy); if mv>0.5 then local fl=math.sqrt(f.x*f.x+f.y*f.y); local a=math.deg(math.acos(math.max(-1,math.min(1,(f.x*dx+f.y*dy)/(fl*mv))))); System.LogAlways(string.format("[CHK] face ang=%.0f v=%.1f at %.0f %.0f",a,mv*2,p.x,p.y)) end end; AtF.last={x=p.x,y=p.y,z=p.z} end; if not AtF.stop then Script.SetTimer(500,AtFTick) end end; AtFTick()'
        Step "the host walks round by the north up to where he lay" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Pause-Game 5
            $mK = New-Mark
            Send-Game host '#local n=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2515,y=2640,z=215},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); n=n+1 end end; System.LogAlways("[CHK] soldiers around shot: "..n)'
            $k = Wait-Log host '^\[CHK\] soldiers around shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            # (put at the way's start, then 2.5 m steps along it: the companion's game sees him walk it)
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2503.8,y=2661.9,z=System.GetTerrainElevation({x=2503.8,y=2661.9,z=0})+0.5},{x=0,y=0,z=0})'
            Pause-Game 3
            $mW = New-Mark
            Send-Game host '#CoopTestWalk={pts={{2503.8,2661.9},{2511.6,2704.2},{2530.4,2706.5},{2531.0,2665.3},{2520.2,2609.0},{2515.7,2604.6},{2519.4,2601.1}},i=1,f=0}; function CoopTestWalkTick() local w=CoopTestWalk; local a=w.pts[w.i]; local b=w.pts[w.i+1]; if not b then System.LogAlways("[CHK] the host walked round"); return end; local dx,dy=b[1]-a[1],b[2]-a[2]; local len=math.sqrt(dx*dx+dy*dy); w.f=w.f+2.0; if w.f>=len then w.i=w.i+1; w.f=0 else local x,y=a[1]+dx*w.f/len,a[2]+dy*w.f/len; System.GetEntity(g_localActorId):SetWorldPos({x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.3}) end; Script.SetTimer(300,CoopTestWalkTick) end; CoopTestWalkTick()'
            Require ($null -ne (Wait-Log host '^\[CHK\] the host walked round' 90 $mW)) "the host walked round"
            Pause-Game 2
        }
        Step "the companion below the rock, the host down up there" {
            Send-Game host "coop_god 0"
            Send-Game host '#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(c.id,{x=2508,y=2665,z=System.GetTerrainElevation({x=2508,y=2665,z=0})+0.5},{x=0,y=0,z=0}); g_gameRules:CreateHit(g_localActorId,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); System.LogAlways("[CHK] placed as in the user game, the host is down")'
            Pause-Game 1
            Send-Game host "coop_god 1"
            Send-Game companion $face
            Send-Game host $where.Replace("TAG", "host down")
            $h = Find-Log host '^\[CHK\] host down: .* apart (-?\d+) m' -Last
            Require ($h -and [int]$h.Match.Groups[1].Value -ge 40) "the host is down $(if ($h) { $h.Match.Groups[1].Value } else { '?' }) m from the companion"
        }
        Step "the companion comes up and revives him" {
            $m = New-Mark
            $up = Wait-Log host 'Nomad is up again|revived Nomad|Nomad revived' $P.Watch $m
            Send-Game host $where.Replace("TAG", "at the end")
            Send-Game companion '#AtF.stop=true'
            Pause-Game 1
            Check ($null -ne $up) ("the companion revived the host within $($P.Watch) s" + $(if ($up) { ": $($up.Text)" } else { "" }))
            $ways = @(Find-Log host '^\[CoopAgent\] a way for Companion: (\d+) points.*' $m -All)
            $steep = @($ways | Where-Object { $_.Text -match 'too steep' })
            $trail = @(Find-Log companion "along the leader's own trail" $m -All)
            $put = Find-Log host 'Companion put next to Nomad, who is down' $m
            $why = Find-Log companion 'no nearer to Nomad lying .* put next to him' $m
            Check $true ("put next to him: " + $(if ($put) { 'yes' + $(if ($why) { ' (' + ($why.Text -replace '^.*\[CoopAgent\] ', '') + ')' } else { '' }) } else { 'no, it walked' }))
            Check $true ("the host's ways: $($ways.Count), $($steep.Count) of them with slope links left out; walks along the host's trail: $($trail.Count)" + $(if ($trail.Count) { ' (' + ($trail[0].Text -replace '^.*\[CoopAgent\] ', '') + ')' } else { '' }))
            $f = @(Find-Log companion '^\[CHK\] face ang=(\d+) v=([\d.]+)' $m -All)
            $moving = @($f | Where-Object { [double]$_.Match.Groups[2].Value -gt 1.5 })
            $ok = @($moving | Where-Object { [int]$_.Match.Groups[1].Value -le 45 })
            $fast = @($moving | Where-Object { [double]$_.Match.Groups[2].Value -gt 5.5 })
            Check $true ("walking: $($moving.Count) half-seconds, facing its way (45 deg or less) in $($ok.Count), running (over 5.5 m/s) in $($fast.Count)")
            # (facing is measured by vehicle-walk-face: here it slides back down the slope too)
        }
    }
}
