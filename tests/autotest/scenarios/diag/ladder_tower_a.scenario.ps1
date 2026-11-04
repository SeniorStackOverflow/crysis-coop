# The user's game of 2026-11-03: up a watchtower by its ladder (the use key) the companion stayed below,
# standing. Its follow had no ladders: the tower's roof over the host made LeaderUp say no, the host's
# navigation has no ladder links. Here, on Tank (fixture tank1102b), the village tower watchtower_asian3
# (its ladder's foot 2458.3 2852.2 217.7, its top 225.7), nobody alive about: the host up on the
# platform, the companion on the ground 8 m in front of the ladder, following. Expected: it walks to the
# ladder, takes hold of it, climbs and gets off onto the platform by the host; then the host goes down,
# it climbs down after him. Never a fall, never put by the host. The A side (ladder-tower-a,
# COOP_TEST_NO_LADDER=1) runs as before: it stays below.
@{
    Name = "ladder-tower-a"
    Tags = @("diag")
    SummaryRu = "Диагностика, как было: Хост поднялся на вышку (Tank, деревня): компаньон сам идёт к лестнице, забирается по ней на площадку и потом спускается за хостом"
    Session = @{ Fixture = "save:tank1102b"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0"); Env = @{ COOP_TEST_NO_LADDER = "1" } }
    Params = @{ Foot = @(2458.28, 2852.23, 217.67); TopZ = 225.69; Dir = @(0.259, 0.966); Platform = @(2457.63, 2849.79); UpBy = 60; DownBy = 60 }
    Body = {
        param($P)
        $f = $P.Foot; $dir = $P.Dir
        # the ground (or a floor) under x y near z: a ray from 2.5 m above it 8 m down, else the terrain
        $G = 'local function G(x,y,z) if Physics.RayWorldIntersection({x=x,y=y,z=z+2.5},{x=0,y=0,z=-8},1,ent_terrain+ent_static+ent_rigid+ent_sleeping_rigid,g_localActorId,nil,g_HitTable)>0 then local h=g_HitTable[1]; if h and h.pos then return h.pos.z end end return System.GetTerrainElevation({x=x,y=y,z=0}) end; '
        $lines = '^\[CoopAgent\] (goes (up|down) the ladder.*|takes hold of the ladder.*|on the ladder, .*|up the ladder.*|down the ladder.*|off the ladder: .*|gives up the ladder.*|no further .*|leaves the ladder be.*|on a ladder it did not mean.*|Nomad is up on .*|Nomad climbs a ladder.*)'
        function Get-Lines($Since) { @(Find-Log companion $lines $Since -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' }) }
        # the companion's own z every 0.5 s in its own game
        $trace = '#AtL={on=true,t=0}; function AtLTick() if not AtL.on then return end AtL.t=AtL.t+0.5; local e=System.GetEntity(g_localActorId); if e then local p=e:GetWorldPos(); System.LogAlways(string.format("[CHK] lz t=%.1f z=%.2f x=%.2f y=%.2f",AtL.t,p.z,p.x,p.y)) end Script.SetTimer(500,AtLTick) end; AtLTick()'
        function Get-Falls($Since) {
            $z = @(Find-Log companion '^\[CHK\] lz t=([\d.]+) z=(-?[\d.]+)' $Since -All | ForEach-Object { [double]$_.Match.Groups[2].Value })
            $worst = 0.0
            for ($i = 1; $i -lt $z.Count; $i++) { $worst = [Math]::Max($worst, $z[$i - 1] - $z[$i]) }
            [pscustomobject]@{ Samples = $z.Count; Worst = $worst; Low = $(if ($z.Count) { ($z | Measure-Object -Minimum).Minimum } else { 0 }); High = $(if ($z.Count) { ($z | Measure-Object -Maximum).Maximum } else { 0 }) }
        }
        Step "the village tower: nobody alive near it, its ladder as the companion finds it" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Send-Game host "coop_test_laddertrace 1"
            Send-Game companion "coop_test_laddertrace 1"
            Pause-Game 5
            $mK = New-Mark
            Send-Game host '#local p={x=2457.6,y=2849.8,z=222}; local k=0; for _,e in ipairs(System.GetEntitiesInSphere(p,300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then local q={x=2300+k*4,y=2650,z=0}; q.z=System.GetTerrainElevation(q)+0.3; e:SetWorldPos(q); g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] soldiers taken off and shot: "..k)'
            $k = Wait-Log host '^\[CHK\] soldiers taken off and shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            $rx = '^\[CoopTest\] ladder top (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) bottom (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) dir (-?[\d.]+) (-?[\d.]+) up.z (-?[\d.]+) floor (-?[\d.]+)'
            foreach ($role in @("host", "companion")) {
                $mL = New-Mark
                Send-Game $role "coop_test_ladders $($P.Platform[0]) $($P.Platform[1]) 222 12"
                $n = Wait-Log $role '^\[CoopTest\] (\d+) ladders within' 10 $mL
                Pause-Game 0.5
                $all = @(Find-Log $role $rx $mL -All)
                Check $true ("$role`: " + $(if ($n) { $n.Text -replace '^\[CoopTest\] ', '' } else { 'no line' }) + "; " + (($all | ForEach-Object { $_.Text -replace '^\[CoopTest\] ', '' }) -join ' | '))
                $it = @($all | Where-Object { [Math]::Abs([double]$_.Match.Groups[4].Value - $f[0]) -lt 0.3 -and [Math]::Abs([double]$_.Match.Groups[5].Value - $f[1]) -lt 0.3 })
                Require ($it.Count -ge 1) "$role`: the tower's ladder found (its foot $($f -join ' '))"
                if ($role -eq "host") { $script:floor = [double]$it[0].Match.Groups[10].Value }
            }
            Require ($script:floor -gt $P.TopZ - 3.5 -and $script:floor -lt $P.TopZ) ("the floor off its top at {0:N2}" -f $script:floor)
        }
        Step "the host up on the platform, the companion below in front of the ladder" {
            Send-Agent "hold" | Out-Null
            $b = @(($f[0] + $dir[0] * 8.0), ($f[1] + $dir[1] * 8.0), $f[2])
            $script:below = $b
            $mP = New-Mark
            Send-Game host ('#' + $G + 'local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $P.Platform[0] + ',y=' + $P.Platform[1] + ',z=' + ($script:floor + 0.3) + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + $b[0] + ',y=' + $b[1] + ',z=G(' + ($b -join ',') + ')+0.3},{x=0,y=0,z=0}); System.LogAlways("[CHK] placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] placed' 5 $mP)) "both put there"
            for ($try = 0; $try -lt 2; $try++) {
                Send-Game companion ('#' + $G + 'System.GetEntity(g_localActorId):SetWorldPos({x=' + $b[0] + ',y=' + $b[1] + ',z=G(' + ($b -join ',') + ')+0.3})')
                Pause-Game 0.5
                $mA = New-Mark
                Send-Agent ("goto " + ($b -join " ")) | Out-Null
                if (Wait-Log companion '^\[CoopAgent\] arrived: holding there' 25 $mA) { break }
                Send-Agent "hold" | Out-Null
            }
            Send-Game host "coop_test_key jump 1"
            Pause-Game 0.3
            Send-Game host "coop_test_key jump 0"
            Pause-Game 3
            $mS = New-Mark
            Send-Game host '#local h=System.GetEntity(g_localActorId):GetWorldPos(); System.LogAlways(string.format("[CHK] host at %.1f %.1f %.1f",h.x,h.y,h.z))'
            Send-Game companion '#local n=System.GetEntityByName("Nomad"); local c=System.GetEntity(g_localActorId); if n and c then local p=n:GetWorldPos(); local q=c:GetWorldPos(); System.LogAlways(string.format("[CHK] sees the host at %.1f %.1f %.1f, itself at %.1f %.1f %.1f",p.x,p.y,p.z,q.x,q.y,q.z)) end'
            $hz = Wait-Log host '^\[CHK\] host at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mS
            $sees = Wait-Log companion '^\[CHK\] sees the host at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+), itself at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mS
            Require ($hz -and [double]$hz.Match.Groups[3].Value -ge $script:floor - 0.5) ("the host on the platform (" + $(if ($hz) { $hz.Text } else { 'no line' }) + ")")
            Require ($sees -and [double]$sees.Match.Groups[3].Value -ge $script:floor - 0.5 -and [double]$sees.Match.Groups[6].Value -lt $script:floor - 4.0) ("the companion's game: the host up there, itself below (" + $(if ($sees) { $sees.Text } else { 'no line' }) + ")")
        }
        Step "following: up the ladder after him" {
            Send-Game companion $trace
            Start-Watch @() @($P.Platform[0], $P.Platform[1], $script:floor)
            $m = New-Mark
            $script:upMark = $m
            Send-Agent "follow" | Out-Null
            $up = Wait-Log companion '^\[CoopAgent\] (up the ladder|off the ladder: |gives up the ladder)' $P.UpBy $m
            Pause-Game 3
            $w = @(Get-Watch $m)
            $last = if ($w.Count) { $w[-1] } else { $null }
            $got = Get-Lines $m
            Check $true ("its lines: " + $(if ($got.Count) { ($got | Select-Object -First 12) -join ' | ' } else { 'none' }))
            $hostLines = @(Find-Log host '^\[CoopLadder\] .*|^\[CoopAgent\] Companion (was|fell|caught).*' $m -All | ForEach-Object { $_.Text })
            Check $true ("the host's lines: " + $(if ($hostLines.Count) { ($hostLines | Select-Object -First 8) -join ' | ' } else { 'none' }))
            $fl = Get-Falls $m
            Check $true ("its z in its own game: {0} samples, {1:N2} to {2:N2}, the worst drop in 0.5 s {3:N2} m" -f $fl.Samples, $fl.Low, $fl.High, $fl.Worst)
            Check ($null -ne $up -and $up.Text -notmatch 'gives up') ("it climbed: " + $(if ($up) { $up.Text -replace '^\[CoopAgent\] ', '' } else { "nothing within $($P.UpBy) s" }))
            Check ($last -and $last.Z -ge $script:floor - 0.5 -and $last.Dh -le 5.0) ("on the platform by the host (the host's game: " + $(if ($last) { "z {0:N1}, {1:N1} m from him" -f $last.Z, $last.Dh } else { 'no watch' }) + ")")
            Check ($fl.Worst -lt 2.0) ("no fall ({0:N2} m at most in 0.5 s)" -f $fl.Worst)
            Check ((Count-Log host '^\[CoopAgent\] Companion (caught up with|fell out of the world)' $m) -eq 0) "never put by the host"
        }
        Step "the host goes down: it climbs down after him" {
            $d = @(($f[0] + $dir[0] * 10.0), ($f[1] + $dir[1] * 10.0), $f[2])
            $m = New-Mark
            Send-Game host ('#' + $G + 'g_gameRules.game:MovePlayer(g_localActorId,{x=' + $d[0] + ',y=' + $d[1] + ',z=G(' + ($d -join ',') + ')+0.3},{x=0,y=0,z=0})')
            Pause-Game 0.5
            Send-Game host "coop_test_key jump 1"
            Pause-Game 0.3
            Send-Game host "coop_test_key jump 0"
            Set-WatchGoal $d
            $dn = Wait-Log companion '^\[CoopAgent\] (down the ladder|off the ladder: |gives up the ladder)' $P.DownBy $m
            Pause-Game 4
            $w = @(Get-Watch $m)
            $last = if ($w.Count) { $w[-1] } else { $null }
            $got = Get-Lines $m
            Check $true ("its lines: " + $(if ($got.Count) { ($got | Select-Object -First 12) -join ' | ' } else { 'none' }))
            $fl = Get-Falls $m
            Check $true ("its z in its own game: {0} samples, {1:N2} to {2:N2}, the worst drop in 0.5 s {3:N2} m" -f $fl.Samples, $fl.Low, $fl.High, $fl.Worst)
            Check ($null -ne $dn -and $dn.Text -notmatch 'gives up') ("it climbed down: " + $(if ($dn) { $dn.Text -replace '^\[CoopAgent\] ', '' } else { "nothing within $($P.DownBy) s" }))
            Check ($last -and $last.Z -le $f[2] + 1.5 -and $last.Dh -le 12.0) ("down by the host (" + $(if ($last) { "z {0:N1}, {1:N1} m from him" -f $last.Z, $last.Dh } else { 'no watch' }) + ")")
            Check ($fl.Worst -lt 2.0) ("no fall ({0:N2} m at most in 0.5 s)" -f $fl.Worst)
            Check ((Count-Log host '^\[CoopAgent\] Companion (caught up with|fell out of the world)' $m) -eq 0) "never put by the host"
            Send-Game companion '#AtL.on=false'
        }
        Step "the host up on the platform again: it climbs after him" {
            $m = New-Mark
            Send-Game companion $trace
            Send-Game host ('#g_gameRules.game:MovePlayer(g_localActorId,{x=' + $P.Platform[0] + ',y=' + $P.Platform[1] + ',z=' + ($script:floor + 0.3) + '},{x=0,y=0,z=0})')
            Pause-Game 0.5
            Send-Game host "coop_test_key jump 1"
            Pause-Game 0.3
            Send-Game host "coop_test_key jump 0"
            Set-WatchGoal @($P.Platform[0], $P.Platform[1], $script:floor)
            $up = Wait-Log companion '^\[CoopAgent\] (up the ladder|off the ladder: |gives up the ladder)' $P.UpBy $m
            Pause-Game 3
            $w = @(Get-Watch $m)
            $last = if ($w.Count) { $w[-1] } else { $null }
            $got = Get-Lines $m
            Check $true ("its lines: " + $(if ($got.Count) { ($got | Select-Object -First 12) -join ' | ' } else { 'none' }))
            Check ($null -ne $up -and $up.Text -notmatch 'gives up') ("it climbed again: " + $(if ($up) { $up.Text -replace '^\[CoopAgent\] ', '' } else { "nothing within $($P.UpBy) s" }))
            Require ($last -and $last.Z -ge $script:floor - 0.5) ("on the platform again (" + $(if ($last) { "z {0:N1}, {1:N1} m from him" -f $last.Z, $last.Dh } else { 'no watch' }) + ")")
        }
        Step "the host goes down by the tower's foot and is shot there: it comes down the ladder and revives him" {
            $d = @(($f[0] + $dir[0] * 5.0), ($f[1] + $dir[1] * 5.0), $f[2])
            $m = New-Mark
            Send-Game host "coop_god 0"
            Send-Game host ('#' + $G + 'g_gameRules.game:MovePlayer(g_localActorId,{x=' + $d[0] + ',y=' + $d[1] + ',z=G(' + ($d -join ',') + ')+0.3},{x=0,y=0,z=0}); System.LogAlways("[CHK] the host below")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the host below' 5 $m)) "the host put below the tower"
            Pause-Game 1.5
            Send-Game host '#g_gameRules:CreateHit(g_localActorId,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); System.LogAlways("[CHK] the host shot")'
            Pause-Game 1
            Send-Game host "coop_god 1"
            Set-WatchGoal $d
            $rev = Wait-Log host 'revived Nomad|Nomad revived|Nomad is up again' 90 $m
            Pause-Game 2
            $got = Get-Lines $m
            $fl = Get-Falls $m
            Check $true ("its lines: " + $(if ($got.Count) { ($got | Select-Object -First 12) -join ' | ' } else { 'none' }))
            Check $true ("its z in its own game: {0} samples, {1:N2} to {2:N2}, the worst drop in 0.5 s {3:N2} m" -f $fl.Samples, $fl.Low, $fl.High, $fl.Worst)
            Check (@($got | Where-Object { $_ -match '^goes down the ladder after Nomad' }).Count -ge 1) "it took the ladder down to him"
            Check ($null -ne $rev) ("it revived the host within 90 s" + $(if ($rev) { ": " + $rev.Text } else { "" }))
            Check ($fl.Worst -lt 2.0) ("no fall ({0:N2} m at most in 0.5 s)" -f $fl.Worst)
            Check ((Count-Log host '^\[CoopAgent\] Companion (caught up with|fell out of the world)|Companion put next to Nomad' $m) -eq 0) "never put by the host"
            Send-Game companion '#AtL.on=false'
        }
        Stop-Watch
    }
}
