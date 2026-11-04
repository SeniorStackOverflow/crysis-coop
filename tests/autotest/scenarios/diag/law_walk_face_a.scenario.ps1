# The user's game of 2026-11-02: on its walk to a place for a LAW shot at Tank's AA gun AB2_AAA_02 the
# companion walked sideways and backwards (the LAW's walk set no look: the view stayed where it was while
# the way turned). Here (fixture tank1102, Tank_07, the gun standing): everybody about shot, a LAW for the
# companion, it 60-70 m from the gun below the rock as in his game, the order "law AB2_AAA_02". Measured in
# its own game twice a second: the angle between where it faces and where it moves, its speed.
# Expected: it faces its way, runs where the way is long; the LAW is fired. The A side runs as before.
@{
    Name = "law-walk-face-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: Поход компаньона к месту выстрела из гранатомёта по зенитке Tank: идёт лицом вперёд, а не боком, бежит на длинном пути, стреляет"
    Session = @{ Fixture = "save:tank1102"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Env = @{ COOP_TEST_OLD_MOVE = "1" } }
    Params = @{ Target = "AB2_AAA_02"; Wait = 120 }
    Body = {
        param($P)
        $face = '#AtF={n=0}; function AtFTick() local e=System.GetEntity(g_localActorId); if e then local p=e:GetWorldPos(); local f=e:GetDirectionVector(1); if AtF.last then local dx,dy=p.x-AtF.last.x,p.y-AtF.last.y; local mv=math.sqrt(dx*dx+dy*dy); if mv>0.5 then local fl=math.sqrt(f.x*f.x+f.y*f.y); local a=math.deg(math.acos(math.max(-1,math.min(1,(f.x*dx+f.y*dy)/(fl*mv))))); System.LogAlways(string.format("[CHK] face ang=%.0f v=%.1f at %.0f %.0f",a,mv*2,p.x,p.y)) end end; AtF.last={x=p.x,y=p.y,z=p.z} end; if not AtF.stop then Script.SetTimer(500,AtFTick) end end; AtFTick()'
        Step "the gun alone, a LAW for the companion, both below the rock" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Pause-Game 5
            $mK = New-Mark
            Send-Game host '#local n=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2505,y=2610,z=215},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and not e.actor:GetLinkedVehicleId() then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); n=n+1 end end; local g=System.GetEntityByName("AB2_AAA_02"); System.LogAlways("[CHK] soldiers around shot: "..n.."; the gun "..tostring(g and g.vehicle and not g.vehicle:IsDestroyed()))'
            $k = Wait-Log host '^\[CHK\] soldiers around shot: (\d+); the gun (\S+)' 10 $mK
            Require ($k -and $k.Match.Groups[2].Value -eq 'true') $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            # (out of the tank first: in the save the host drives it, the companion joins him at its gun)
            Send-Game host "coop_test_enter out"
            Pause-Game 6
            Send-Game host "coop_test_give Companion LAW"
            Pause-Game 2
            Send-Game host '#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=2490,y=2668,z=System.GetTerrainElevation({x=2490,y=2668,z=0})+0.5},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=2480,y=2672,z=System.GetTerrainElevation({x=2480,y=2672,z=0})+0.5},{x=0,y=0,z=0}); System.LogAlways("[CHK] placed")'
            Pause-Game 3
        }
        Step "the order: the LAW at the gun; how it walks there" {
            Send-Game companion $face
            $m = New-Mark
            Send-Agent ("law " + $P.Target) | Out-Null
            $fired = Wait-Log companion ('fires the LAW at ' + $P.Target) $P.Wait $m
            Send-Game companion '#AtF.stop=true'
            Pause-Game 1
            Check ($null -ne $fired) ("it fired the LAW at the gun" + $(if ($fired) { "" } else { " (not within $($P.Wait) s)" }))
            $go = Find-Log companion 'goes to \[[^\]]*\] for a shot at' $m
            Check $true ("its walk: " + $(if ($go) { $go.Text -replace '^.*\[CoopAgent\] ', '' } else { 'no walk logged (a shot from where it stood?)' }))
            $f = @(Find-Log companion '^\[CHK\] face ang=(\d+) v=([\d.]+)' $m -All)
            $moving = @($f | Where-Object { [double]$_.Match.Groups[2].Value -gt 1.5 })
            $ok = @($moving | Where-Object { [int]$_.Match.Groups[1].Value -le 45 })
            $back = @($moving | Where-Object { [int]$_.Match.Groups[1].Value -gt 100 })
            $fast = @($moving | Where-Object { [double]$_.Match.Groups[2].Value -gt 5.5 })
            Check $true ("walking: $($moving.Count) half-seconds; facing its way (45 deg or less) $($ok.Count), backwards (over 100) $($back.Count), running (over 5.5 m/s) $($fast.Count)")
            Require ($moving.Count -ge 6) "it walked (6 half-seconds or more)"
            Check ($ok.Count -ge 0.75 * $moving.Count) "it faces its way: $($ok.Count) of $($moving.Count)"
        }
    }
}
