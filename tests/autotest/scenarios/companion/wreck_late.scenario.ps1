# The companion's wait at a vehicle shot almost to pieces by a downed teammate
# (40 s, then it goes to him anyway) counted from when its game first found the
# vehicle by him: from the downing, however far off it was. It waited out its
# 40 s far away - crouched 30-40 m off, of no use to him - and then went in to
# him at the car while they still shot (the review, 2026-10-26). Now the wait
# begins when it is within 15 m of him or of the vehicle with the danger on.
# Here, on fixture harbor1025 by the border gate: an empty LTV shot almost to
# pieces in the host's game, the host down by it, the companion 30 m and more
# off (it walks back to where it was told to hold, ~57 m), its fire held,
# shot at now and then. Expected on the dev build: its wait ("keeps
# away from it") begins where it stands, 25 m and more from him: FAIL. Fixed:
# it comes to within 15 m first, then keeps away from the car: PASS.
@{
    Name = "companion-wreck-late"
    Tags = @("companion", "combat", "revive", "regress")
    SummaryRu = "Хост лежит у почти взорванной машины, компаньон в 30 м под огнём: сначала подходит к нему, а потом ждёт подальше от машины, а не пережидает свои 40 с там, где стоял"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; CarAt = @(2104.2, 2971.5); CarYaw = -0.887; Body = @(2100.5, 2969.0); CompanionAt = @(2087.0, 2942.0)
        Foe = "Border_Left_FrontGate2"; Damage = 0.92; Watch = 30; HitEvery = 4; KeepAway = 7.5; FarFromBody = 30; WaitWithin = 20
    }
    Body = {
        param($P)
        Step "the car shot almost to pieces in the host's game" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local keep=System.GetEntityByName("' + $P.Foe + '"); local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2104,y=2971,z=105},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and (not keep or e.id~=keep.id) then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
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
        Step "the host down by the car, the companion far off, shot at now and then" {
            $b = $P.Body; $c = $P.CompanionAt
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $b[0] + ',' + $b[1] + '),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0}); System.LogAlways("[CHK] players placed")')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            Pause-Game 2
            $mP = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Foe + '"); if e and e.actor:GetHealth()>0 then if e:IsHidden() then e:Event_Enable() end; local t={x=2179,y=2984,z=0}; t.z=System.GetTerrainElevation(t)+0.3; e:SetWorldPos(t); pcall(function() e.actor:SetMaxHealth(30000); e.actor:SetHealth(30000) end); System.LogAlways("[CHK] foe placed") end')
            Require ($null -ne (Wait-Log host '^\[CHK\] foe placed' 10 $mP)) "a soldier at the gate"
            Start-Watch @($P.Foe)
            $script:downMark = New-Mark
            # (its fire held: no enemy of its own, the danger is the rounds)
            Send-Agent "free" | Out-Null
            Send-Agent "fire hold" | Out-Null
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 0.5
            Send-Game host "coop_god 2"
            $hit = '#local c=System.GetEntityByName("Companion"); local e=System.GetEntityByName("' + $P.Foe + '"); if c and e then g_gameRules:CreateHit(c.id,e.id,e.id,10,nil,nil,nil,"bullet") end'
            Send-Game host $hit
            # (where it was when its wait began: the newest watch sample when its
            # "keeps away" line comes - up to a second late, 2-4 m on its way:
            # at most 20 m, 15 m and that; the dev build begins where it stands,
            # 30 m and more off)
            $script:keptAt = $null
            $keepRx = '^\[CoopAgent\] Nomad lies by ' + [regex]::Escape($P.Car) + ', shot almost to pieces'
            $end = (Get-Date).AddSeconds($P.Watch)
            $nextHit = (Get-Date).AddSeconds($P.HitEvery)
            while ((Get-Date) -lt $end) {
                if ((Get-Date) -ge $nextHit) { Send-Game host $hit; $nextHit = (Get-Date).AddSeconds($P.HitEvery) }
                if (-not $script:keptAt -and (Find-Log companion $keepRx $script:downMark)) {
                    $w = @(Get-Watch $script:downMark)
                    if ($w.Count) { $script:keptAt = $w[-1] }
                }
                Pause-Game 0.5
            }
            Send-Game host "coop_god 1"
            Stop-Watch
        }
        Step "its wait began close to him, away from the car" {
            $w = @(Get-Watch $script:downMark)
            Require ($w.Count -ge 10) "the watch ran ($($w.Count) samples)"
            $body = $P.Body; $car = $P.CarAt
            $fromBody = { param($s) [Math]::Sqrt([Math]::Pow($s.X - $body[0], 2) + [Math]::Pow($s.Y - $body[1], 2)) }
            $atDown = & $fromBody $w[0]
            Require ($atDown -ge $P.FarFromBody) ("{0:N1} m from him when he went down (at least {1})" -f $atDown, $P.FarFromBody)
            $kept = Find-Log companion ('^\[CoopAgent\] Nomad lies by ' + [regex]::Escape($P.Car) + ', shot almost to pieces') $script:downMark
            Check ($null -ne $kept) ("it knew he lies by a car about to blow (" + $(if ($kept) { $kept.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }) + ")")
            $began = if ($script:keptAt) { & $fromBody $script:keptAt } else { -1 }
            Check ($script:keptAt -and $began -le $P.WaitWithin) ("its wait began {0:N1} m from him (at most {1}: close to him, not where it stood)" -f $began, $P.WaitWithin)
            $near = @($w | Where-Object { $_.Hp -gt 0 } | ForEach-Object { [Math]::Sqrt([Math]::Pow($_.X - $car[0], 2) + [Math]::Pow($_.Y - $car[1], 2)) })
            $closest = if ($near.Count) { ($near | Measure-Object -Minimum).Minimum } else { -1 }
            $revived = $null -ne (Find-Log host 'Nomad is up again|revived Nomad|Nomad revived' $script:downMark)
            Check $true ("closest to the car {0:N1} m, at the end {1:N1} m from him; revived {2}" -f $closest, (& $fromBody $w[-1]), $revived)
            Check ($closest -ge $P.KeepAway) ("kept {0:N1} m from the car at the closest (at least {1})" -f $closest, $P.KeepAway)
        }
        Send-Agent "fire on" | Out-Null
    }
}
