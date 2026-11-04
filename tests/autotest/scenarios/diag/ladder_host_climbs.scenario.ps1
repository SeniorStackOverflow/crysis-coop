# The user's way up a watchtower (2026-11-03): he walks to the ladder, presses the use key (F), climbs and
# steps off onto the platform; the companion stood below. Here on Tank (fixture tank1102b), the village
# tower: the host at the ladder's foot looking at it, the use key, forward held until he is off at its top;
# the companion following from 8 m off. Expected: the host's own climb works in a coop game as ever, the
# companion's game notes the ladder he climbed ("Nomad climbs a ladder"), and it climbs up after him.
@{
    Name = "ladder-host-climbs"
    Tags = @("companion", "navigation", "regress")
    SummaryRu = "Хост сам лезет на вышку клавишей «использовать» (как пользователь 03.11): его подъём работает, компаньон запоминает лестницу и поднимается следом"
    Session = @{ Fixture = "save:tank1102b"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0") }
    Params = @{ Foot = @(2458.28, 2852.23, 217.67); TopZ = 225.69; Dir = @(0.259, 0.966); Platform = @(2457.63, 2849.79); Yaw = 2.88; ClimbBy = 30; UpBy = 60 }
    Body = {
        param($P)
        $f = $P.Foot; $dir = $P.Dir
        $G = 'local function G(x,y,z) if Physics.RayWorldIntersection({x=x,y=y,z=z+2.5},{x=0,y=0,z=-8},1,ent_terrain+ent_static+ent_rigid+ent_sleeping_rigid,g_localActorId,nil,g_HitTable)>0 then local h=g_HitTable[1]; if h and h.pos then return h.pos.z end end return System.GetTerrainElevation({x=x,y=y,z=0}) end; '
        $lines = '^\[CoopAgent\] (goes (up|down) the ladder.*|takes hold of the ladder.*|on the ladder, .*|up the ladder.*|down the ladder.*|off the ladder: .*|gives up the ladder.*|no further .*|leaves the ladder be.*|on a ladder it did not mean.*|Nomad is up on .*|Nomad climbs a ladder.*|.* is on the ladder too.*)'
        function Get-Lines($Since) { @(Find-Log companion $lines $Since -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' }) }
        Step "the village tower: nobody alive near it, its floor" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_test_laddertrace 1"
            Send-Game companion "coop_test_laddertrace 1"
            Pause-Game 5
            $mK = New-Mark
            Send-Game host '#local p={x=2457.6,y=2849.8,z=222}; local k=0; for _,e in ipairs(System.GetEntitiesInSphere(p,300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then local q={x=2300+k*4,y=2650,z=0}; q.z=System.GetTerrainElevation(q)+0.3; e:SetWorldPos(q); g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] soldiers taken off and shot: "..k)'
            $k = Wait-Log host '^\[CHK\] soldiers taken off and shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            $mL = New-Mark
            Send-Game host "coop_test_ladders $($P.Platform[0]) $($P.Platform[1]) 222 12"
            $l = Wait-Log host '^\[CoopTest\] ladder top .* floor (-?[\d.]+)' 10 $mL
            Require ($null -ne $l) "the tower's ladder found"
            $script:floor = [double]$l.Match.Groups[1].Value
        }
        Step "the host at the ladder's foot looking at it, the companion 8 m off" {
            Send-Agent "hold" | Out-Null
            $b = @(($f[0] + $dir[0] * 8.0), ($f[1] + $dir[1] * 8.0), $f[2])
            $s = @(($f[0] + $dir[0] * 0.9), ($f[1] + $dir[1] * 0.9), $f[2])
            $mP = New-Mark
            Send-Game host ('#' + $G + 'local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $s[0] + ',y=' + $s[1] + ',z=G(' + ($s -join ',') + ')+0.1},{x=0,y=0,z=' + $P.Yaw + '}); g_gameRules.game:MovePlayer(c.id,{x=' + $b[0] + ',y=' + $b[1] + ',z=G(' + ($b -join ',') + ')+0.3},{x=0,y=0,z=0}); System.LogAlways("[CHK] placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mP)) "both put there"
            for ($try = 0; $try -lt 2; $try++) {
                Send-Game companion ('#' + $G + 'System.GetEntity(g_localActorId):SetWorldPos({x=' + $b[0] + ',y=' + $b[1] + ',z=G(' + ($b -join ',') + ')+0.3})')
                Pause-Game 0.5
                $mA = New-Mark
                Send-Agent ("goto " + ($b -join " ")) | Out-Null
                if (Wait-Log companion '^\[CoopAgent\] arrived: holding there' 25 $mA) { break }
                Send-Agent "hold" | Out-Null
            }
            Send-Agent "follow" | Out-Null
            Pause-Game 2
            Send-Game host "coop_test_view $($P.Yaw) 0.1"
            Pause-Game 1
        }
        Step "the host: the use key at the ladder, forward held: up and off onto the platform" {
            Start-Watch @() @($P.Platform[0], $P.Platform[1], $script:floor)
            $m = New-Mark
            $script:climbMark = $m
            Send-Game host "coop_test_view $($P.Yaw) 0.1"
            Send-Game host "coop_test_key use 1"
            Pause-Game 0.2
            Send-Game host "coop_test_key use 0"
            $on = Wait-Log host '^\[CoopLadderTrace\] server Nomad: .* on 1 ' 5 $m
            Require ($null -ne $on) "the host took hold of the ladder by the use key"
            Send-Game host "coop_test_key moveforward 1"
            $off = Wait-Log host '^\[CoopLadder\] Nomad off the ladder \(the server; reason 1\)' $P.ClimbBy $m
            Pause-Game 1
            Send-Game host "coop_test_key moveforward 0"
            Pause-Game 1
            $mH = New-Mark
            Send-Game host '#local h=System.GetEntity(g_localActorId):GetWorldPos(); System.LogAlways(string.format("[CHK] host at %.2f %.2f %.2f",h.x,h.y,h.z))'
            $hz = Wait-Log host '^\[CHK\] host at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mH
            Check ($null -ne $off) ("the host stepped off its top: " + $(if ($off) { $off.Text -replace '^\[CoopLadder\] ', '' } else { "not within $($P.ClimbBy) s" }))
            Require ($hz -and [double]$hz.Match.Groups[3].Value -ge $script:floor - 0.5) ("the host on the platform (" + $(if ($hz) { $hz.Text -replace '^\[CHK\] ', '' } else { 'no line' }) + ")")
            $noted = Find-Log companion '^\[CoopAgent\] Nomad climbs a ladder' $m
            Check ($null -ne $noted) ("the companion's game noted his ladder: " + $(if ($noted) { $noted.Text -replace '^\[CoopAgent\] ', '' } else { 'no line' }))
        }
        Step "the companion climbs up after him" {
            $m = $script:climbMark
            $up = Wait-Log companion '^\[CoopAgent\] (up the ladder|off the ladder: |gives up the ladder)' $P.UpBy $m
            Pause-Game 3
            $w = @(Get-Watch $m)
            $last = if ($w.Count) { $w[-1] } else { $null }
            $got = Get-Lines $m
            Check $true ("its lines: " + $(if ($got.Count) { ($got | Select-Object -First 12) -join ' | ' } else { 'none' }))
            Check ($null -ne $up -and $up.Text -notmatch 'gives up') ("it climbed: " + $(if ($up) { $up.Text -replace '^\[CoopAgent\] ', '' } else { "nothing within $($P.UpBy) s" }))
            Check ($last -and $last.Z -ge $script:floor - 0.5 -and $last.Dh -le 5.0) ("on the platform by the host (" + $(if ($last) { "z {0:N1}, {1:N1} m from him" -f $last.Z, $last.Dh } else { 'no watch' }) + ")")
            Check ((Count-Log host '^\[CoopAgent\] Companion (caught up with|fell out of the world)' $m) -eq 0) "never put by the host"
        }
        Stop-Watch
    }
}
