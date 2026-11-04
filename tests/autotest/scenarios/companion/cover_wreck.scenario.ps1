# The companion behind a car the soldiers shoot to pieces: a client never
# learned a vehicle's damage (its game had them all at 0.00), so it got down
# right by one about to blow ("gets down where it is (hidden)" - the car hid
# it) and stayed; the camp's jeep blew up by it in the autotester's
# crossfire-camp. Now the host's game tells it how near each vehicle is to
# blowing up (its hull). Here, on fixture harbor1025 by the border gate: an
# empty LTV, the companion hidden behind it from the gate's soldier, his
# rounds on it: it gets down behind the car. Then the car's hull is shot half
# to pieces. Expected on the dev build: it stays down by the car: FAIL. Fixed:
# away from it, 7.5 m and more: PASS.
@{
    Name = "companion-cover-wreck"
    Tags = @("companion", "combat", "tactics", "regress")
    SummaryRu = "Компаньон за машиной с наполовину простреленным корпусом: под огнём не залегает у неё, а уходит подальше (знает повреждения из игры хоста)"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV1"; CarAt = @(2104.2, 2971.5); CarYaw = -0.887; CompanionAt = @(2100.2, 2970.8); HostAt = @(2092.0, 2985.0)
        Foe = "Border_Left_FrontGate2"; Hull = 0.6; Watch = 20; Away = 7.5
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
            Pause-Game 1
            Send-Agent "hold" | Out-Null
            Pause-Game 2
            $mP = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Foe + '"); if e and e.actor:GetHealth()>0 then if e:IsHidden() then e:Event_Enable() end; local t={x=2179,y=2984,z=0}; t.z=System.GetTerrainElevation(t)+0.3; e:SetWorldPos(t); pcall(function() e.actor:SetMaxHealth(30000); e.actor:SetHealth(30000) end); System.LogAlways("[CHK] foe placed") end')
            Require ($null -ne (Wait-Log host '^\[CHK\] foe placed' 10 $mP)) "a soldier at the gate"
        }
        Step "his rounds on it behind the car, the car still whole: down behind it" {
            Start-Watch @($P.Foe)
            $script:fireMark = New-Mark
            Send-Agent "free" | Out-Null
            Send-Agent "fire on" | Out-Null
            Send-Game host "coop_god 2"
            Send-Game companion '#pcall(function() System.GetEntity(g_localActorId).actor:SetNanoSuitEnergy(40) end)'
            for ($i = 0; $i -lt 6; $i++) {
                Send-Game host ('#local c=System.GetEntityByName("Companion"); local e=System.GetEntityByName("' + $P.Foe + '"); if c and e then g_gameRules:CreateHit(c.id,e.id,e.id,12,nil,nil,nil,"bullet") end')
                Pause-Game 1.5
            }
            $w = @(Get-Watch $script:fireMark)
            $car = $P.CarAt
            $now = if ($w.Count) { [Math]::Sqrt([Math]::Pow($w[-1].X - $car[0], 2) + [Math]::Pow($w[-1].Y - $car[1], 2)) } else { 99 }
            Check $true ("by the car after its first hits: {0:N1} m from it" -f $now)
            Require ($now -lt $P.Away) ("down by the car while it was whole ({0:N1} m)" -f $now)
        }
        Step "the car shot half to pieces meanwhile: it gets away from it" {
            $script:knowMark = New-Mark
            $hull = 0.0; $tries = 0; $d = $null
            while ($hull -lt $P.Hull -and $tries -lt 40) {
                $tries++
                $step = if ($hull -ge 0.4) { 6 } else { 20 }
                Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p=v:GetWorldPos(); p.z=p.z+1.0; v.vehicle:OnHit(v.id,g_localActorId,' + $step + ',p,2.5,"explosion",true)')
                Pause-Game 0.3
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
            $own = Find-Log companion ('^\[CoopAgent\] ' + [regex]::Escape($P.Car) + ' is damaged ([\d.]+)') $script:knowMark -Last
            Check $true ("its game heard: " + $(if ($own) { $own.Text -replace '^\[CoopAgent\] ', '' } else { 'nothing' }))
            $m = New-Mark
            $end = (Get-Date).AddSeconds($P.Watch)
            while ((Get-Date) -lt $end) {
                Send-Game host ('#local c=System.GetEntityByName("Companion"); local e=System.GetEntityByName("' + $P.Foe + '"); if c and e then g_gameRules:CreateHit(c.id,e.id,e.id,12,nil,nil,nil,"bullet") end')
                Pause-Game 1.5
            }
            Send-Game host "coop_god 1"
            Stop-Watch
            $w = @(Get-Watch $m)
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            $car = $P.CarAt
            $last = @($w | Where-Object { $_.Hp -gt 0 } | Select-Object -Last 6 | ForEach-Object { [Math]::Sqrt([Math]::Pow($_.X - $car[0], 2) + [Math]::Pow($_.Y - $car[1], 2)) })
            $endDist = if ($last.Count) { ($last | Measure-Object -Minimum).Minimum } else { -1 }
            $moves = @(Find-Log companion '^\[CoopAgent\] (hurt \(.*|its cover is by .*|shot in cover.*|cannot get to its cover.*)' $script:fireMark -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            $covers = @(Find-Log host '^\[CoopAgent\] cover for Companion from (.*)' $script:fireMark -All | ForEach-Object { $_.Match.Groups[1].Value })
            Check $true ("its moves: " + $(if ($moves.Count) { ($moves | Select-Object -First 6) -join ' | ' } else { 'none' }))
            Check $true ("covers: " + $(if ($covers.Count) { ($covers | Select-Object -First 4) -join ' | ' } else { 'none' }))
            Check ($endDist -ge $P.Away) ("away from the car at the end ({0:N1} m at the closest of its last 3 s, at least {1})" -f $endDist, $P.Away)
        }
        Send-Agent "fire on" | Out-Null
    }
}
