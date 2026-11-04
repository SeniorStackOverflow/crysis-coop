# The user's game of 2026-10-26 (Harbor, the border gate after the LTV ride;
# companion.log 1597-1650, Game.log 1538-1610): out of Land.Asian_LTV2 by the
# gate, hit by the gate's soldiers, it asked for cover; the host's FindCover
# gave it the middle of the car (2104.4 2971.6, the car's origin 2104.2
# 2971.5): ring spots are put on the ground under a parked car, and from inside
# it every ray ends in its body - "hidden" from everybody. Its own squares
# could not reach a spot inside the car, the AI navigation's way (it knows no
# vehicles) was a point 3-5 m back: it went there, back to the car's side, and
# again, for the cover's 20 s. The user: when it hid from the bullets by the
# car it walked to and fro and bumped into the car's side; to hide, go behind
# the car.
# Here: the car where the user left it, the companion where it was then, two
# of the gate's soldiers where they shot from (lasting the fight), three hits
# of the gate's gunner to start its fall back as then. Expected on
# the dev build: a cover inside the car, to and fro at its side: FAIL. Fixed:
# a cover along the car's far side (or none inside it), behind it soon, no to
# and fro: PASS.
@{
    Name = "companion-cover-behind-car"
    Tags = @("companion", "combat", "tactics", "regress")
    SummaryRu = "Укрытие за машиной (как в игре 26.10 у ворот): компаньон заходит за машину с дальней стороны, а не ходит туда-сюда у её борта"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Car = "Land.Asian_LTV2"; CarAt = @(2104.2, 2971.5); CarYaw = -0.887
        CompanionAt = @(2106.4, 2968.1); HostAt = @(2102.0, 2976.0)
        Foes = @("Border_Left_FrontGate2", "Border_Left_Soldier1"); FoesAt = @(@(2179.0, 2984.0), @(2165.0, 2990.0)); FoeHealth = 30000
        Watch = 40; MaxReversals = 1; MaxBump = 1.5; HiddenWithin = 10; HitDamage = 40
    }
    Body = {
        param($P)
        $names = '{' + (($P.Foes | ForEach-Object { '"' + $_ + '"' }) -join ',') + '}'
        Step "the gate: the car where the user left it, two soldiers, the companion by the car" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local keep={}; for _,n in ipairs(' + $names + ') do local e=System.GetEntityByName(n); if e then keep[e.id]=true end end; local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2104,y=2971,z=105},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and not keep[e.id] then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Agent "hold" | Out-Null
            # (no shot at the soldiers while it gets there: it killed one on its way)
            Send-Agent "fire hold" | Out-Null
            $mC = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p={x=' + $P.CarAt[0] + ',y=' + $P.CarAt[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.8; v:SetWorldPos(p); v:SetAngles({x=0,y=0,z=' + $P.CarYaw + '}); v:AwakePhysics(1); System.LogAlways("[CHK] the car placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the car placed' 5 $mC)) "the car is by the gate"
            Pause-Game 3
            $c = $P.CompanionAt; $h = $P.HostAt
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $h[0] + ',' + $h[1] + '),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0}); System.LogAlways("[CHK] players placed")')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            Pause-Game 2
            # (the server's move puts it a little off next to the car: it walks
            # the last bit to the user's spot and holds there)
            $mA = New-Mark
            Send-Agent ("goto " + $c[0] + " " + $c[1] + " 106") | Out-Null
            $arr = Wait-Log companion '^\[CoopAgent\] arrived: holding there' 25 $mA
            $mW = New-Mark
            Send-Game companion '#local p=System.GetEntity(g_localActorId):GetWorldPos(); System.LogAlways(string.format("[CHK] companion at %.1f %.1f %.1f",p.x,p.y,p.z))'
            $at = Wait-Log companion '^\[CHK\] companion at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mW
            $off = if ($at) { [Math]::Sqrt([Math]::Pow([double]$at.Match.Groups[1].Value - $c[0], 2) + [Math]::Pow([double]$at.Match.Groups[2].Value - $c[1], 2)) } else { 99 }
            Require ($null -ne $arr -and $off -lt 2.2) ("the companion where it stood then (" + $(if ($at) { $at.Text } else { 'no line' }) + ")")
            # (the soldiers woken and put there only now: awake, they drew it into
            # a fight on its way to the spot)
            $f = $P.FoesAt
            $mP = New-Mark
            Send-Game host ('#local at={{' + $f[0][0] + ',' + $f[0][1] + '},{' + $f[1][0] + ',' + $f[1][1] + '}}; local n=0; for i,nm in ipairs(' + $names + ') do local e=System.GetEntityByName(nm); if e and e.actor:GetHealth()>0 then if e:IsHidden() then e:Event_Enable() end; local t={x=at[i][1],y=at[i][2],z=0}; t.z=System.GetTerrainElevation(t)+0.3; e:SetWorldPos(t); pcall(function() e.actor:SetMaxHealth(' + $P.FoeHealth + '); e.actor:SetHealth(' + $P.FoeHealth + ') end); n=n+1 end end; System.LogAlways("[CHK] foes placed: "..n)')
            $fp = Wait-Log host '^\[CHK\] foes placed: (\d+)' 10 $mP
            Require ($fp -and [int]$fp.Match.Groups[1].Value -ge 1) ("the gate's soldiers are there (" + $(if ($fp) { $fp.Text } else { 'no line' }) + ")")
            # the car's box on the map (its middle, its axes, its local bounds)
            $mB = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p=v:GetWorldPos(); local r=v:GetDirectionVector(0); local fw=v:GetDirectionVector(1); local mn,mx=v:GetLocalBBox(); System.LogAlways(string.format("[CHK] car %.2f %.2f %.2f r %.3f %.3f f %.3f %.3f box %.2f %.2f %.2f %.2f",p.x,p.y,p.z,r.x,r.y,fw.x,fw.y,mn.x,mn.y,mx.x,mx.y))')
            $cb = Wait-Log host '^\[CHK\] car (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) r (-?[\d.]+) (-?[\d.]+) f (-?[\d.]+) (-?[\d.]+) box (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $mB
            Require ($null -ne $cb) "the car's box is known"
            $g = $cb.Match.Groups
            $script:car = [pscustomobject]@{ X = [double]$g[1].Value; Y = [double]$g[2].Value; Rx = [double]$g[4].Value; Ry = [double]$g[5].Value; Fx = [double]$g[6].Value; Fy = [double]$g[7].Value
                MinX = [double]$g[8].Value; MinY = [double]$g[9].Value; MaxX = [double]$g[10].Value; MaxY = [double]$g[11].Value }
            Check $true ($cb.Text -replace '^\[CHK\] ', '')
            Start-Watch $P.Foes
            $script:fightMark = New-Mark
            # (the companion takes damage; three rounds of the gate's machine
            # gun as in the user's game - Border_Left_FrontGate2's ShiTen, 72 m:
            # the energy 200 -> 76, "hurt: falls back to cover" - while it stands
            # where it was then, holding there)
            Send-Agent "fire on" | Out-Null
            Send-Game host "coop_god 2"
            Send-Game companion '#pcall(function() System.GetEntity(g_localActorId).actor:SetNanoSuitEnergy(200) end)'
            Pause-Game 1
            for ($i = 0; $i -lt 3; $i++) {
                Send-Game host ('#local c=System.GetEntityByName("Companion"); local e=System.GetEntityByName("' + $P.Foes[0] + '"); if c and e then g_gameRules:CreateHit(c.id,e.id,e.id,' + $P.HitDamage + ',nil,nil,nil,"bullet") end')
                Pause-Game 0.6
            }
            Send-Agent "free" | Out-Null
        }
        Step "the fight by the car" {
            $m = $script:fightMark
            Pause-Game $P.Watch
            Send-Game host "coop_god 1"
            Stop-Watch
            $car = $script:car
            # in the car's frame: across (right), along (forward)
            function Get-Local($x, $y) { $dx = $x - $car.X; $dy = $y - $car.Y; [pscustomobject]@{ A = $dx * $car.Rx + $dy * $car.Ry; L = $dx * $car.Fx + $dy * $car.Fy } }
            function Test-InCar($x, $y, [double]$m) { $l = Get-Local $x $y; $l.A -ge $car.MinX - $m -and $l.A -le $car.MaxX + $m -and $l.L -ge $car.MinY - $m -and $l.L -le $car.MaxY + $m }
            $w = @(Get-Watch $m)
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            # the covers it was given: "at x y z" (new), or the end of the way it asked for after it
            $goals = @()
            foreach ($a in @(Find-Log host '^\[CoopAgent\] cover for Companion from \S+: .* at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+),' $m -All)) { $goals += [pscustomobject]@{ X = [double]$a.Match.Groups[1].Value; Y = [double]$a.Match.Groups[2].Value; Src = 'cover' } }
            foreach ($a in @(Find-Log host '^\[CoopAgent\] a way for Companion: .*;(-?[\d.]+) (-?[\d.]+) (-?[\d.]+)$' $m -All)) { $goals += [pscustomobject]@{ X = [double]$a.Match.Groups[1].Value; Y = [double]$a.Match.Groups[2].Value; Src = 'way' } }
            $inside = @($goals | Where-Object { Test-InCar $_.X $_.Y 0.3 })
            $answers = @(Find-Log host '^\[CoopAgent\] cover for Companion from (.*)' $m -All | ForEach-Object { $_.Match.Groups[1].Value })
            # to and fro by the car: moves of 0.2 m and more in opposite directions, within 4 m of it
            $rev = 0; $prev = $null
            for ($i = 1; $i -lt $w.Count; $i++) {
                $dx = $w[$i].X - $w[$i - 1].X; $dy = $w[$i].Y - $w[$i - 1].Y
                if ([Math]::Sqrt($dx * $dx + $dy * $dy) -lt 0.2 -or $w[$i].Hp -le 0) { continue }
                $near = [Math]::Sqrt([Math]::Pow($w[$i].X - $car.X, 2) + [Math]::Pow($w[$i].Y - $car.Y, 2)) -le 4.0
                if ($prev -and $near -and ($dx * $prev[0] + $dy * $prev[1]) / ([Math]::Sqrt($dx * $dx + $dy * $dy) * [Math]::Sqrt($prev[0] * $prev[0] + $prev[1] * $prev[1])) -lt -0.5) { $rev++ }
                $prev = @($dx, $dy)
            }
            $bump = 0.5 * @($w | Where-Object { $_.Hp -gt 0 -and $_.Mv -lt 0.1 -and $_.Wall -eq 1 -and [Math]::Sqrt([Math]::Pow($_.X - $car.X, 2) + [Math]::Pow($_.Y - $car.Y, 2)) -le 3.5 }).Count
            $dmg = @(Find-Log host '^\[Coop\] DAMAGE player Companion by ' $m -All)
            $first = if ($dmg.Count) { $dmg[0].No } else { 0 }
            $after = @($w | Where-Object { $_.No -gt $first -and $_.Hp -gt 0 })
            $hid = @($after | Where-Object { $_.Seen -eq 0 } | Select-Object -First 1)
            $hidT = if ($after.Count -and $hid.Count) { $hid[0].T - $after[0].T } else { -1 }
            $seen = if ($after.Count) { @($after | Where-Object { $_.Seen -gt 0 }).Count / $after.Count } else { 0 }
            $down = $null -ne (Find-Log host '^\[Coop\] Companion is down' $m)
            $moves = @(Find-Log companion '^\[CoopAgent\] (hurt \(.*|shot in cover.*|cannot get to its cover.*|the cover offered .*|its own squares find no way to where it goes.*)' $m -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            Check $true ("covers: " + $(if ($answers.Count) { ($answers | Select-Object -First 5) -join ' | ' } else { 'none' }))
            Check $true ("its moves: " + $(if ($moves.Count) { ($moves | Select-Object -First 8) -join ' | ' } else { 'none' }))
            Check $true ("hits taken {0}, down {1}; hidden {2} s after the first hit, seen {3:P0} of the fight after it; to and fro {4}, pressed at the car {5} s" -f $dmg.Count, $down, $hidT, $seen, $rev, $bump)
            Check ($inside.Count -eq 0) ("no cover inside the car ({0} of {1}{2})" -f $inside.Count, $goals.Count, $(if ($inside.Count) { ": " + (($inside | ForEach-Object { "{0} {1:N1} {2:N1}" -f $_.Src, $_.X, $_.Y }) -join ', ') } else { "" }))
            Check ($rev -le $P.MaxReversals) "no to and fro by the car ($rev reversals, at most $($P.MaxReversals))"
            Check ($bump -le $P.MaxBump) "not pressed against the car ($bump s, at most $($P.MaxBump))"
            # (how soon it is out of their sight depends on the fight more than on
            # the car: both builds 2.5-20 s in runs of 2026-10-26)
            Check $true "out of their sight $hidT s after its first hit"
        }
    }
}
