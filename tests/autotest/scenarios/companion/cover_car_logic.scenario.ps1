# The host's choice of cover in the user's gate case of 2026-10-26, as it was
# (companion-cover-behind-car tells the story): Land.Asian_LTV2 where the user
# left it, the companion where it stood when Border_Left_FrontGate2's machine
# gun hit it (2106.4 2968.1), him at the gate (2179 2984). coop_test_cover asks
# the host's FindCover for it as if it stood there, and at 24 places round the
# car - with the places as they were before ("old": the user's answer was the
# middle of the car, 2104.4 2971.6) and as they are now. Expected: old - some
# answers inside the car; now - none inside a vehicle.
@{
    Name = "companion-cover-car-logic"
    Tags = @("companion", "combat", "tactics", "regress")
    SummaryRu = "Выбор укрытия хостом у машины (игра 26.10, ворота; 24 точки вокруг): по старым правилам бывает внутри машины, по новым - никогда"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV2"; CarAt = @(2104.2, 2971.5); CarYaw = -0.887
        From = @(2106.4, 2968.1, 106.0); Foe = "Border_Left_FrontGate2"; FoeAt = @(2179.0, 2984.0)
    }
    Body = {
        param($P)
        Step "the gate as the user had it" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local keep=System.GetEntityByName("' + $P.Foe + '"); local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2104,y=2971,z=105},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and (not keep or e.id~=keep.id) then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            $mC = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p={x=' + $P.CarAt[0] + ',y=' + $P.CarAt[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.8; v:SetWorldPos(p); v:SetAngles({x=0,y=0,z=' + $P.CarYaw + '}); v:AwakePhysics(1); System.LogAlways("[CHK] the car placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the car placed' 5 $mC)) "the car is by the gate"
            $mP = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Foe + '"); if e and e.actor:GetHealth()>0 then if e:IsHidden() then e:Event_Enable() end; local t={x=' + $P.FoeAt[0] + ',y=' + $P.FoeAt[1] + ',z=0}; t.z=System.GetTerrainElevation(t)+0.3; e:SetWorldPos(t); System.LogAlways("[CHK] foe placed") end')
            Require ($null -ne (Wait-Log host '^\[CHK\] foe placed' 10 $mP)) "the gate's gunner is there"
            # (the host by the car as then, the companion away: the answer is for
            # the place given, not where it stands)
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2102,y=2976,z=106.5},{x=0,y=0,z=0})'
            Pause-Game 4
            $mB = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p=v:GetWorldPos(); System.LogAlways(string.format("[CHK] car at %.2f %.2f %.2f",p.x,p.y,p.z))')
            $cb = Wait-Log host '^\[CHK\] car at (-?[\d.]+) (-?[\d.]+)' 5 $mB
            Require ($cb -and [Math]::Abs([double]$cb.Match.Groups[1].Value - $P.CarAt[0]) -lt 0.5 -and [Math]::Abs([double]$cb.Match.Groups[2].Value - $P.CarAt[1]) -lt 0.5) ("the car stands where the user left it (" + $(if ($cb) { $cb.Text } else { 'no line' }) + ")")
        }
        Step "the host's cover for it there and round the car, as before and now" {
            $f = $P.From
            $m = New-Mark
            Send-Game host ("coop_test_cover Companion " + ($f -join " ") + " " + $P.Foe + " old")
            Pause-Game 0.5
            Send-Game host ("coop_test_cover Companion " + ($f -join " ") + " " + $P.Foe)
            Pause-Game 0.5
            # (and from 24 places round the car, 3-5 m from its middle: which of
            # the rings' places falls in the car depends on where it stands)
            foreach ($r in @(3.0, 4.0, 5.0)) {
                for ($k = 0; $k -lt 8; $k++) {
                    $a = $k * [Math]::PI / 4
                    $x = [Math]::Round($P.CarAt[0] + $r * [Math]::Cos($a), 1); $y = [Math]::Round($P.CarAt[1] + $r * [Math]::Sin($a), 1)
                    Send-Game host ("coop_test_cover Companion $x $y $($f[2]) " + $P.Foe + " old")
                    Send-Game host ("coop_test_cover Companion $x $y $($f[2]) " + $P.Foe)
                }
                Pause-Game 1
            }
            Pause-Game 1
            $old = @(Find-Log host '^\[CoopTest\] cover \(old rules\) for .*: (.*)$' $m -All)
            $new = @(Find-Log host '^\[CoopTest\] cover for Companion .*: (.*)$' $m -All)
            Require ($old.Count -ge 20 -and $new.Count -ge 20) "the host answered ($($old.Count) as before, $($new.Count) now)"
            Check $true ("the user's place, as before: " + $old[0].Match.Groups[1].Value + "; now: " + $new[0].Match.Groups[1].Value)
            $oldIn = @($old | Where-Object { $_.Text -match 'inside ' })
            $newIn = @($new | Where-Object { $_.Text -match 'inside ' })
            $newNone = @($new | Where-Object { $_.Text -match 'none found' }).Count
            Check $true ("as before inside a vehicle: " + $(if ($oldIn.Count) { ($oldIn | Select-Object -First 4 | ForEach-Object { $_.Text -replace '^\[CoopTest\] ', '' }) -join ' | ' } else { 'none' }))
            Check ($oldIn.Count -ge 1) "as before some answers lie inside the car ($($oldIn.Count) of $($old.Count)): the user's case"
            Check ($newIn.Count -eq 0) ("now none inside a vehicle ($($newIn.Count) of $($new.Count)" + $(if ($newIn.Count) { ": " + $newIn[0].Text } else { "" }) + "); none found $newNone")
        }
    }
}
