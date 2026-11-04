# A client never learns a vehicle's damage: in the user's game of 2026-10-26
# the companion's game had Land.Asian_LTV2 at 0.00 while the host's had it at
# 0.03-0.05 (and the camp's jeep at 0.996 in the autotester's crossfire-camp
# before it blew up by the host's body). So the companion's checks for a
# vehicle shot to pieces next to it - no cover there, no shot past it, no
# revive by it while they shoot - never fired. Now the host's game tells it
# (OnPath op 5). Here, on fixture harbor1025 by the border gate: an empty LTV
# shot almost to pieces in the host's game, the host down right by it, the
# companion 15 m off and hit now and then by a soldier. Expected on the dev
# build: its game knows nothing of the damage, it goes to revive him by the
# car: FAIL. Fixed: "Land.Asian_LTV1 is damaged" from the host's game, it keeps
# away from the car while it is shot at: PASS.
@{
    Name = "companion-wreck-keepaway"
    Tags = @("companion", "combat", "revive", "regress")
    SummaryRu = "Компаньон знает повреждения машины из игры хоста: хост лежит у почти взорванной машины - под огнём компаньон держится от неё подальше"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; CarAt = @(2104.2, 2971.5); CarYaw = -0.887; Body = @(2100.5, 2969.0); CompanionAt = @(2088.0, 2962.0)
        Foe = "Border_Left_FrontGate2"; Damage = 0.92; Watch = 25; KeepAway = 7.5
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
            # (blasts on it as the vehicle's own OnHit takes them - a rule's hit
            # with no place did nothing - until its hull, what blows it up at 1,
            # is at the damage wanted)
            # (what its game hears of it from the host's: from the first blast on)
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
        }
        Step "the companion's game knows it" {
            $m = $script:damagedAt
            $told = Wait-Log companion ('^\[CoopAgent\] ' + [regex]::Escape($P.Car) + ' is damaged (0\.9\d*|1\.\d+) \(the host''s game; its own game has ([\d.-]+)\)') 15 $m
            $mO = New-Mark
            Send-Game companion ("coop_test_vehdamage " + $P.Car)
            $own = Wait-Log companion ('^\[CoopTest\] vehicle ' + [regex]::Escape($P.Car) + ' damage ([\d.]+)') 5 $mO
            Check $true ("its own game's figure: " + $(if ($own) { $own.Match.Groups[1].Value } else { 'no line' }))
            Check ($null -ne $told) ("its game learned the damage from the host's (" + $(if ($told) { $told.Text -replace '^\[CoopAgent\] ', '' } else { 'nothing' }) + ")")
        }
        Step "the host down by the car, the companion under fire 15 m off" {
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
            Send-Agent "free" | Out-Null
            Send-Agent "fire on" | Out-Null
            Send-Game host "coop_god 0", "coop_test_kill Nomad"
            Pause-Game 1
            # (the companion takes the soldier's rounds - with everybody immortal
            # its game heard of none of them)
            Send-Game host "coop_god 2"
            # (the soldier's rounds on it now and then: shot at, it keeps away)
            $end = (Get-Date).AddSeconds($P.Watch)
            while ((Get-Date) -lt $end) {
                Send-Game host ('#local c=System.GetEntityByName("Companion"); local e=System.GetEntityByName("' + $P.Foe + '"); if c and e then g_gameRules:CreateHit(c.id,e.id,e.id,10,nil,nil,nil,"bullet") end')
                Pause-Game 2.5
            }
            Send-Game host "coop_god 1"
            Stop-Watch
        }
        Step "it kept away from the car while shot at" {
            $m = $script:downMark
            $w = @(Get-Watch $m)
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            $car = $P.CarAt
            $near = @($w | Where-Object { $_.Hp -gt 0 } | ForEach-Object { [Math]::Sqrt([Math]::Pow($_.X - $car[0], 2) + [Math]::Pow($_.Y - $car[1], 2)) })
            $closest = if ($near.Count) { ($near | Measure-Object -Minimum).Minimum } else { -1 }
            $kept = Find-Log companion ('^\[CoopAgent\] Nomad lies by ' + [regex]::Escape($P.Car) + ', shot almost to pieces') $m
            $revived = $null -ne (Find-Log host 'Companion revived Nomad|revived Nomad$' $m)
            Check $true ("closest to the car {0:N1} m; revived {1}" -f $closest, $revived)
            Check ($null -ne $kept) ("it knew he lies by a car about to blow (" + $(if ($kept) { $kept.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }) + ")")
            Check ($closest -ge $P.KeepAway) ("kept {0:N1} m from the car at the closest (at least {1})" -f $closest, $P.KeepAway)
        }
        Send-Agent "fire on" | Out-Null
    }
}
