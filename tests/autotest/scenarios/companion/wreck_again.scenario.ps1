# The companion's 40 s wait at a vehicle shot almost to pieces by a downed
# teammate was kept per vehicle, never per downing: down a second time by the
# same vehicle (a hull at 0.95 does not burn out, it stands for minutes) and
# the 40 s were long gone - it revived him right by it while they shot (the
# review, 2026-10-26). Here, on fixture harbor1025 by the border gate: an
# empty LTV shot almost to pieces in the host's game, the host down by it with
# nobody shooting - the companion revives him (its game found the car by him
# then) - and 45 s later down again by it, the companion now shot at. Expected
# on the dev build: it stays by him at the car, revives him there while shot
# at: FAIL. Fixed: it keeps away from the car again: PASS.
@{
    Name = "companion-wreck-again"
    Tags = @("companion", "combat", "revive", "regress")
    SummaryRu = "Хост второй раз падает у той же почти взорванной машины: под огнём компаньон снова держится от неё подальше"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; CarAt = @(2104.2, 2971.5); CarYaw = -0.887; Body = @(2100.5, 2969.0); CompanionAt = @(2093.0, 2964.0)
        Foe = "Border_Left_FrontGate2"; Damage = 0.92; Between = 45; Watch = 25; KeepAway = 7.5
    }
    Body = {
        param($P)
        Step "the car shot almost to pieces in the host's game" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local keep=System.GetEntityByName("' + $P.Foe + '"); local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2104,y=2971,z=105},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and (not keep or e.id~=keep.id) then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; if keep then keep:Hide(1); pcall(function() AI.SetIgnorant(keep.id,1); AI.ChangeParameter(keep.id,AIPARAM_SIGHTRANGE,0) end) end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Agent "hold" | Out-Null
            Send-Agent "fire hold" | Out-Null
            $mC = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p={x=' + $P.CarAt[0] + ',y=' + $P.CarAt[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.8; v:SetWorldPos(p); v:SetAngles({x=0,y=0,z=' + $P.CarYaw + '}); v:AwakePhysics(1); System.LogAlways("[CHK] the car placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the car placed' 5 $mC)) "the car is by the gate"
            Pause-Game 3
            $script:damagedAt = New-Mark
            $dmg = 0.0; $tries = 0; $d = $null
            while ($dmg -lt $P.Damage -and $tries -lt 60) {
                $tries++
                $step = if ($dmg -ge 0.75) { 4 } elseif ($dmg -ge 0.5) { 10 } else { 20 }
                Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p=v:GetWorldPos(); p.z=p.z+1.0; v.vehicle:OnHit(v.id,g_localActorId,' + $step + ',p,2.5,"explosion",true)')
                Pause-Game 0.3
                $mD = New-Mark
                Send-Game host ("coop_test_vehdamage " + $P.Car)
                $d = Wait-Log host ('^\[CoopTest\] vehicle ' + [regex]::Escape($P.Car) + ' damage .*destroyed (\d), components hit:(.*)$') 5 $mD
                if ($d) {
                    if ($d.Match.Groups[1].Value -eq '1') { break }
                    $hull = [regex]::Match($d.Match.Groups[2].Value, '\bHull=([\d.]+)', 'IgnoreCase')
                    if ($hull.Success) { $dmg = [double]$hull.Groups[1].Value }
                }
            }
            Check $true ("its hull at {0:N2} in the host's game after {1} blasts" -f $dmg, $tries)
            Require ($dmg -ge $P.Damage -and $d -and $d.Match.Groups[1].Value -eq '0') ("the car shot almost to pieces and standing (" + $(if ($d) { $d.Text -replace '^\[CoopTest\] ', '' } else { 'no line' }) + ")")
            $told = Wait-Log companion ('^\[CoopAgent\] ' + [regex]::Escape($P.Car) + ' is damaged (0\.9\d*|1\.\d+) \(the host''s game') 15 $script:damagedAt
            Require ($null -ne $told) ("its game learned the damage from the host's (" + $(if ($told) { $told.Text -replace '^\[CoopAgent\] ', '' } else { 'nothing' }) + ")")
        }
        Step "the host down by the car, nobody shooting: the companion revives him" {
            $b = $P.Body; $c = $P.CompanionAt
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $b[0] + ',' + $b[1] + '),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0}); System.LogAlways("[CHK] players placed")')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            Pause-Game 2
            $script:firstDown = Get-Date
            $m1 = New-Mark
            Send-Agent "free" | Out-Null
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 1
            Send-Game host "coop_god 1"
            $up = Wait-Log host 'Nomad is up again|revived Nomad|Nomad revived' 40 $m1
            Require ($null -ne $up) ("revived with nobody shooting" + $(if ($up) { ": " + $up.Text } else { "" }))
        }
        Step "45 s later down by the same car again, the companion shot at" {
            # (the soldier at the gate only for the rounds' shooter, hidden and blind:
            # left alone he shot the car to pieces through the companion by it - the
            # car gone, it rightly revived him by the wreck - or it shot him dead, and
            # a dead man's rounds count for nothing)
            $mP = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Foe + '"); if e and e.actor:GetHealth()>0 then local t={x=2179,y=2984,z=0}; t.z=System.GetTerrainElevation(t)+0.3; e:SetWorldPos(t); pcall(function() e.actor:SetMaxHealth(30000); e.actor:SetHealth(30000) end); System.LogAlways("[CHK] foe placed") end')
            Require ($null -ne (Wait-Log host '^\[CHK\] foe placed' 10 $mP)) "a soldier at the gate"
            $wait = $P.Between - ((Get-Date) - $script:firstDown).TotalSeconds
            if ($wait -gt 0) { Pause-Game $wait }
            # (the host back where he lay, by the car)
            $b = $P.Body
            Send-Game host ('#local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $b[0] + ',' + $b[1] + '),{x=0,y=0,z=0})')
            Pause-Game 1
            Start-Watch @($P.Foe)
            $script:downMark = New-Mark
            Send-Agent "fire on" | Out-Null
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 1
            Send-Game host "coop_god 2"
            $end = (Get-Date).AddSeconds($P.Watch)
            while ((Get-Date) -lt $end) {
                Send-Game host ('#local c=System.GetEntityByName("Companion"); local e=System.GetEntityByName("' + $P.Foe + '"); if c and e then g_gameRules:CreateHit(c.id,e.id,e.id,10,nil,nil,nil,"bullet") end')
                Pause-Game 2.5
            }
            Send-Game host "coop_god 1"
            Stop-Watch
        }
        Step "it kept away from the car the second time too" {
            $w = @(Get-Watch $script:downMark)
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            $blown = Find-Log companion ([regex]::Escape($P.Car) + ' is destroyed') $script:damagedAt
            Require ($null -eq $blown) "the car stood all the time"
            $car = $P.CarAt
            $dist = @($w | Where-Object { $_.Hp -gt 0 } | ForEach-Object { [Math]::Sqrt([Math]::Pow($_.X - $car[0], 2) + [Math]::Pow($_.Y - $car[1], 2)) })
            $start = if ($dist.Count) { $dist[0] } else { -1 }
            $endDist = if ($dist.Count -ge 6) { ($dist | Select-Object -Last 6 | Measure-Object -Minimum).Minimum } else { -1 }
            $revived = $null -ne (Find-Log host 'Nomad is up again|revived Nomad|Nomad revived' $script:downMark)
            Check $true ("from the car: {0:N1} m at the downing, {1:N1} m at the end; revived {2}" -f $start, $endDist, $revived)
            Check ($endDist -ge $P.KeepAway) ("away from the car at the end ({0:N1} m at the closest of its last 3 s, at least {1})" -f $endDist, $P.KeepAway)
            # (the dev build revived him right by the car while it was shot at)
            Check (-not $revived) "no revive by the car while shot at"
        }
        Send-Agent "fire on" | Out-Null
    }
}
