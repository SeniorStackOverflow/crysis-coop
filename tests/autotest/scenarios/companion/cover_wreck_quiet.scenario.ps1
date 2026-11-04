# The companion falling back hurt behind a car the soldiers shoot to pieces
# gives up its place by the car (the host's game tells it how near each
# vehicle is to blowing up), but out of their sight - not hit, not seeing
# them - and with no other cover it crouched right there, "out of sight,
# recovering", while they shot the car until it blew (the review,
# 2026-10-26: its step away from a wreck ran only under fire). Now it steps
# away crouched while the step still hides it. Here, on fixture harbor1025 by
# the border gate: an empty LTV, the companion behind it from the gate's
# soldier, asking for no cover (coop_test_nocover 1); one round and its health
# set low - it falls back, gets down behind the car - then the car shot half
# to pieces and no more rounds. Expected without the step out of sight: it stays
# crouched by the car: FAIL. Fixed: "out of their sight: away from it", it
# moves away from the car: PASS.
@{
    Name = "companion-cover-wreck-quiet"
    Tags = @("companion", "combat", "tactics", "regress")
    SummaryRu = "Компаньон отступает раненый за машиной, её простреливают наполовину: даже когда в него больше не стреляют и укрытия нет, он отходит от неё, не выходя на вид"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; CarAt = @(2104.2, 2971.5); CarYaw = -0.887; CompanionAt = @(2100.2, 2970.8); HostAt = @(2097.5, 2968.0)
        Foe = "Border_Left_FrontGate2"; Hull = 0.6; Health = 90; Window = 8; Watch = 14; Near = 7.5; Moved = 1.5; Away = 7.5
    }
    Body = {
        param($P)
        Step "the car by the gate, the companion behind it, the gate's soldier" {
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
            $c = $P.CompanionAt; $h2 = $P.HostAt
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $h2[0] + ',' + $h2[1] + '),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0}); System.LogAlways("[CHK] players placed")')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            # (no cover from the host's game: where it is, or none)
            Send-Game companion "coop_test_nocover 1"
            Pause-Game 1
            # (held here: held before, it walked back 29 m to where it was told)
            Send-Agent "hold" | Out-Null
            Pause-Game 2
            $mP = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Foe + '"); if e and e.actor:GetHealth()>0 then if e:IsHidden() then e:Event_Enable() end; local t={x=2179,y=2984,z=0}; t.z=System.GetTerrainElevation(t)+0.3; e:SetWorldPos(t); pcall(function() e.actor:SetMaxHealth(30000); e.actor:SetHealth(30000) end); System.LogAlways("[CHK] foe placed") end')
            Require ($null -ne (Wait-Log host '^\[CHK\] foe placed' 10 $mP)) "a soldier at the gate"
        }
        Step "a hit behind the whole car, its health low: it falls back, down where it is" {
            Start-Watch @($P.Foe)
            $script:fireMark = New-Mark
            Send-Agent "free" | Out-Null
            Send-Agent "fire hold" | Out-Null
            Send-Game host "coop_god 2"
            # (one round: the soldier is the danger it knows of; then its health
            # low - a fall back that lasts, its suit's armor took the rounds and
            # the health stayed whole, it was over in 6 s)
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local e=System.GetEntityByName("' + $P.Foe + '"); if c and e then g_gameRules:CreateHit(c.id,e.id,e.id,10,nil,nil,nil,"bullet") end')
            # (its health low only once out of fire, 2 s after the round: under
            # fire it ran off 8 m and more before the car was hit)
            Pause-Game 2.5
            Send-Game host ('#local c=System.GetEntityByName("Companion"); if c then c.actor:SetHealth(' + $P.Health + '); System.LogAlways("[CHK] its health set: "..c.actor:GetHealth()) end')
            $hurt = Wait-Log companion '^\[CoopAgent\] hurt \((.*)' 4 $script:fireMark
            Require ($null -ne $hurt) ("it falls back (" + $(if ($hurt) { $hurt.Text -replace '^\[CoopAgent\] ', '' } else { 'no fall back' }) + ")")
        }
        Step "the car shot half to pieces at once, no more rounds" {
            $script:blastMark = New-Mark
            $hull = 0.0; $tries = 0; $d = $null
            while ($hull -lt $P.Hull -and $tries -lt 8) {
                $tries++
                Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p=v:GetWorldPos(); p.z=p.z+1.0; v.vehicle:OnHit(v.id,g_localActorId,30,p,2.5,"explosion",true)')
                Pause-Game 0.2
                $mD = New-Mark
                Send-Game host ("coop_test_vehdamage " + $P.Car)
                $d = Wait-Log host ('^\[CoopTest\] vehicle ' + [regex]::Escape($P.Car) + ' damage .*destroyed (\d), components hit:(.*)$') 5 $mD
                if ($d) {
                    if ($d.Match.Groups[1].Value -eq '1') { break }
                    $h = [regex]::Match($d.Match.Groups[2].Value, '\bHull=([\d.]+)', 'IgnoreCase')
                    if ($h.Success) { $hull = [double]$h.Groups[1].Value }
                }
            }
            Require ($hull -ge $P.Hull -and $d -and $d.Match.Groups[1].Value -eq '0') ("its hull half shot and standing (" + $(if ($d) { $d.Text -replace '^\[CoopTest\] ', '' } else { 'no line' }) + ")")
            $script:wreckMark = New-Mark
            $w = @(Get-Watch $script:blastMark)
            $car = $P.CarAt
            $script:atWreck = if ($w.Count) { [Math]::Sqrt([Math]::Pow($w[-1].X - $car[0], 2) + [Math]::Pow($w[-1].Y - $car[1], 2)) } else { 99 }
            Require ($script:atWreck -lt $P.Near) ("by the car when it was shot half to pieces ({0:N1} m)" -f $script:atWreck)
            Pause-Game $P.Watch
            Send-Game host "coop_god 1"
            Stop-Watch
        }
        Step "out of their sight it got away from the car" {
            $w = @(Get-Watch $script:wreckMark)
            Require ($w.Count -ge 10) "the watch ran ($($w.Count) samples)"
            $car = $P.CarAt
            $t0 = $w[0].T
            $dist = @($w | Where-Object { $_.Hp -gt 0 -and $_.T - $t0 -le $P.Window } | ForEach-Object { [Math]::Sqrt([Math]::Pow($_.X - $car[0], 2) + [Math]::Pow($_.Y - $car[1], 2)) })
            $farthest = if ($dist.Count) { ($dist | Measure-Object -Maximum).Maximum } else { -1 }
            $seenPart = @($w | Where-Object { $_.T - $t0 -le $P.Window -and $_.Seen -gt 0 }).Count
            $moves = @(Find-Log companion '^\[CoopAgent\] (hurt \(.*|its cover is by .*|by .*: away from it|recovered .*|the fall back is over.*|shot in cover.*)' $script:fireMark -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            Check $true ("its moves: " + $(if ($moves.Count) { ($moves | Select-Object -First 6) -join ' | ' } else { 'none' }))
            Check $true ("{0:N1} m from the car when it was shot half to pieces, {1:N1} m at the farthest in the next {2} s; in the soldier's sight {3} of {4} samples" -f $script:atWreck, $farthest, $P.Window, $seenPart, $dist.Count)
            $step = Find-Log companion '^\[CoopAgent\] by .*, shot half to pieces \([\d.]+\), out of their sight: away from it' $script:blastMark
            Check ($null -ne $step) ("out of their sight it stepped away (" + $(if ($step) { $step.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }) + ")")
            Check ($farthest -ge $P.Away -or $farthest - $script:atWreck -ge $P.Moved) ("away from the car within {0} s ({1:N1} m, from {2:N1})" -f $P.Window, $farthest, $script:atWreck)
        }
        Send-Game companion "coop_test_nocover 0"
        Send-Agent "fire on" | Out-Null
    }
}
