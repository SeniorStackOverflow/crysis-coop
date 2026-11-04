# The user's game of 2026-11-02: the companion walked sideways and backwards to where it went (no look on
# those walks: to a place for a LAW shot, to the leader's vehicle, to a thing; its view stayed where it
# was). Here (fixture tank1102, Tank_07): the host in his tank, the companion put 45 m from it looking 90
# degrees off; it walks to the tank to get in. Measured in its own game twice a second: the angle between
# where it faces and where it moves, its speed. Expected: it faces its way. The A side runs as before.
@{
    Name = "vehicle-walk-face-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: Компаньон идёт к машине хоста лицом вперёд, а не боком (поход к машине, как к месту выстрела из гранатомёта в игре 02.11)"
    Session = @{ Fixture = "save:tank1102"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Env = @{ COOP_TEST_OLD_MOVE = "1" } }
    Params = @{ Vehicle = "AB1_player_tank_asian"; Off = 45; Wait = 60 }
    Body = {
        param($P)
        $v = $P.Vehicle
        $face = '#AtF={n=0}; function AtFTick() local e=System.GetEntity(g_localActorId); if e then local p=e:GetWorldPos(); local f=e:GetDirectionVector(1); if AtF.last then local dx,dy=p.x-AtF.last.x,p.y-AtF.last.y; local mv=math.sqrt(dx*dx+dy*dy); if mv>0.5 then local fl=math.sqrt(f.x*f.x+f.y*f.y); local a=math.deg(math.acos(math.max(-1,math.min(1,(f.x*dx+f.y*dy)/(fl*mv))))); System.LogAlways(string.format("[CHK] face ang=%.0f v=%.1f at %.0f %.0f",a,mv*2,p.x,p.y)) end end; AtF.last={x=p.x,y=p.y,z=p.z} end; if not AtF.stop then Script.SetTimer(500,AtFTick) end end; AtFTick()'
        Step "the host in his tank, the companion 45 m off looking aside" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Pause-Game 5
            Send-Game host ('#local t=System.GetEntityByName("' + $v + '"):GetWorldPos(); local n=0; for _,e in ipairs(System.GetEntitiesInSphere(t,350) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); n=n+1 end end; System.LogAlways("[CHK] soldiers around shot: "..n)')
            # (out of the tank: in the save he drives it and the companion joins him at its gun)
            Send-Game host "coop_test_enter out"
            Pause-Game 8
            $m = New-Mark
            # (the companion 45 m west of the tank looking north, the host by the tank)
            Send-Game host ('#local t=System.GetEntityByName("' + $v + '"):GetWorldPos(); local c=System.GetEntityByName("Companion"); local x,y=t.x-' + $P.Off + ',t.y; g_gameRules.game:MovePlayer(c.id,{x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.5},{x=0,y=0,z=0}); System.LogAlways(string.format("[CHK] companion put at %.0f %.0f, the tank at %.0f %.0f",x,y,t.x,t.y))')
            Require ($null -ne (Wait-Log host '^\[CHK\] companion put at' 10 $m)) "the companion put 45 m off"
            Pause-Game 2
            Send-Game companion $face
            $mE = New-Mark
            Send-Game host ("coop_test_enter " + $v + " 1")
            Require ($null -ne (Wait-Log host ('Nomad entered vehicle ' + $v) 20 $mE)) "the host drives $v"
        }
        Step "it walks to the tank" {
            $m = New-Mark
            $got = Wait-Log host ('Companion entered vehicle ' + $v) $P.Wait $m
            Send-Game companion '#AtF.stop=true'
            Pause-Game 1
            Check $true ("it got in: " + $(if ($got) { 'yes' } else { "no, not within $($P.Wait) s" }))
            $f = @(Find-Log companion '^\[CHK\] face ang=(\d+) v=([\d.]+)' $m -All)
            $moving = @($f | Where-Object { [double]$_.Match.Groups[2].Value -gt 1.5 })
            $ok = @($moving | Where-Object { [int]$_.Match.Groups[1].Value -le 45 })
            $side = @($moving | Where-Object { [int]$_.Match.Groups[1].Value -gt 60 })
            $fast = @($moving | Where-Object { [double]$_.Match.Groups[2].Value -gt 5.5 })
            Check $true ("walking: $($moving.Count) half-seconds; facing its way (45 deg or less) $($ok.Count), sideways or backwards (over 60) $($side.Count), running (over 5.5 m/s) $($fast.Count)")
            Require ($moving.Count -ge 6) "it walked (6 half-seconds or more)"
            Check ($ok.Count -ge 0.75 * $moving.Count) "it faces its way: $($ok.Count) of $($moving.Count)"
        }
    }
}
