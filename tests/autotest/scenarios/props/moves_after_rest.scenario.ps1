# Carrying things (CoopProps): "at rest" is only what a thing does at that
# moment. A barrel rolling up a slope stands still for over half a second at the
# turn, the host says it rests, and it rolls back: the joined game kept it 2.42 m
# away (run 261101-110606, 1 throw in 8). So here: thrown as ever, in the air it
# is put on that slope rolling up (the farm, the spot of that run), and later,
# lying still, it gets a push. Both games must end with it at the same spot.
@{
    Name = "props-moves-after-rest"
    Tags = @("props", "sync")
    SummaryRu = "Бочка остановилась на склоне и покатилась обратно, потом её толкнули: у компаньона она там же, где у хоста"
    Session = @{ Fixture = "new:rescue"; Companion = $true }
    Params = @{ Prop = "Storage.rusty_metal_barrel_b35"; Mid = 0.45; RollX = 993.7; RollY = 2125.0; RollSpeed = 1.5; Mass = 51 }
    Body = {
        param($P)
        $n = $P.Prop
        $where = '#local e=System.GetEntityByName("' + $n + '"); if e then local p=e:GetWorldPos(); System.LogAlways(string.format("[CHK] thing TAG at %.2f %.2f %.2f", p.x, p.y, p.z)) else System.LogAlways("[CHK] thing TAG none") end'
        $pw = '#PW={on=true,n="' + $n + '",t=0}; function PWTick() if not PW.on then return end PW.t=PW.t+0.1; local e=System.GetEntityByName(PW.n); if e then local p=e:GetWorldPos(); local x,y,z=p.x,p.y,p.z; local u=e:GetVelocity(); local s=u and math.sqrt(u.x*u.x+u.y*u.y+u.z*u.z) or -1; local vy=u and u.y or 0; System.LogAlways(string.format("[CHK] pw t=%.1f pos=%.2f,%.2f,%.2f v=%.2f vy=%.2f",PW.t,x,y,z,s,vy)) end Script.SetTimer(100,PWTick) end; PWTick()'
        $rx = '^\[CHK\] pw t=([\d.]+) pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) v=(-?[\d.]+) vy=(-?[\d.]+)'
        $restRx = '^\[CoopProp\] ' + [regex]::Escape($n) + ' \(\d+\) rests at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)'
        function Dist($a, $b) { [Math]::Sqrt(($a.X - $b.X) * ($a.X - $b.X) + ($a.Y - $b.Y) * ($a.Y - $b.Y) + ($a.Z - $b.Z) * ($a.Z - $b.Z)) }
        function Get-PW($role, $m) {
            @(Find-Log $role $rx $m -All | ForEach-Object { $g = $_.Match.Groups; [pscustomobject]@{ No = $_.No; X = [double]$g[2].Value; Y = [double]$g[3].Value; Z = [double]$g[4].Value; V = [double]$g[5].Value; Vy = [double]$g[6].Value } })
        }
        function Get-Where([string]$tag) {
            $m = New-Mark
            Send-Game host $where.Replace("TAG", $tag)
            Send-Game companion $where.Replace("TAG", $tag)
            $rt = '^\[CHK\] thing ' + [regex]::Escape($tag) + ' at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)'
            $h = Wait-Log host $rt 10 $m
            $c = Wait-Log companion $rt 10 $m
            $hp = if ($h) { [pscustomobject]@{ X = [double]$h.Match.Groups[1].Value; Y = [double]$h.Match.Groups[2].Value; Z = [double]$h.Match.Groups[3].Value } } else { $null }
            $cp = if ($c) { [pscustomobject]@{ X = [double]$c.Match.Groups[1].Value; Y = [double]$c.Match.Groups[2].Value; Z = [double]$c.Match.Groups[3].Value } } else { $null }
            return @($hp, $cp)
        }
        # (the host's copy has not moved 2 cm for 3 s)
        function Wait-Still($m, [double]$within = 45) {
            $deadline = (Get-Date).AddSeconds($within)
            while ((Get-Date) -lt $deadline) {
                Pause-Game 0.5
                $s = @(Get-PW host $m)
                if ($s.Count -ge 30 -and (Dist $s[-30] $s[-1]) -lt 0.02) { return $true }
            }
            return $false
        }
        Step "the host picks the barrel up" {
            Send-Game host "coop_god 1"
            Pause-Game 15
            $w = Get-Where "start"
            Require ($w[0] -and $w[1]) "the barrel is in both games"
            $hp = $w[0]
            Send-Game host ("#local c=System.GetEntityByName(""Companion""); g_gameRules.game:MovePlayer(c.id,{x=$($hp.X + 6),y=$($hp.Y - 4),z=$($hp.Z + 0.5)},{x=0,y=0,z=0})")
            Pause-Game 2
            Send-Agent "hold" | Out-Null
            # (the ground under the roll, for the log)
            Send-Game host ('#local s=""; for y=2119,2135,2 do s=s..string.format(" %.2f",System.GetTerrainElevation({x=' + $P.RollX + ',y=y,z=0})) end; System.LogAlways("[CHK] ground y=2119..2135 every 2 m:"..s)')
            $script:side = $null
            foreach ($sd in @(@(0, -1), @(0, 1), @(1, 0), @(-1, 0))) {
                $px = $hp.X - $sd[0] * 1.3; $py = $hp.Y - $sd[1] * 1.3
                $yaw = [Math]::Atan2(-$sd[0], $sd[1])
                $pitch = [Math]::Atan2($P.Mid - 1.6, 1.3)
                Send-Game host ("#local p={x=$px,y=$py,z=0}; p.z=System.GetTerrainElevation(p)+0.1; g_gameRules.game:MovePlayer(g_localActorId,p,{x=$pitch,y=0,z=$yaw})")
                Pause-Game 1
                Send-Game host ("#g_localActor:SetAngles({x=$pitch,y=0,z=$yaw})")
                Pause-Game 1
                $m = New-Mark
                Send-Game host "coop_test_key use 1"
                Pause-Game 0.2
                Send-Game host "coop_test_key use 0"
                $ans = Wait-Log host '^\[CoopProp\] Nomad.s left hand: (.*)' 5 $m
                if ($ans -and $ans.Match.Groups[1].Value -like 'a thing*') { $script:side = $sd; break }
            }
            Require ($null -ne $script:side) "the host picked it up"
            Pause-Game 2
            Send-Game host $pw
            Send-Game companion $pw
        }
        Step "it rolls up the slope, stops at the turn and rolls back: the same spot in both games" {
            $sd = $script:side
            $back = [Math]::Atan2($sd[0], -$sd[1])
            Send-Game host ("#g_localActor:SetAngles({x=0.45,y=0,z=$back})")
            Pause-Game 1
            $m = New-Mark
            Send-Game host "coop_test_key use 1"
            Pause-Game 0.15
            Send-Game host "coop_test_key use 0"
            $thrown = Wait-Log host ('^\[CoopProp\] Nomad throws ' + [regex]::Escape($n)) 8 $m
            Require ($null -ne $thrown) "it was thrown"
            # (lying on its side, its axis across the slope: it rolls along y; put to sleep first: no speed of the throw left)
            Send-Game host ('#local e=System.GetEntityByName("' + $n + '"); e:AwakePhysics(0); local p={x=' + $P.RollX + ',y=' + $P.RollY + ',z=0}; p.z=System.GetTerrainElevation(p)+0.4; e:SetWorldPos(p); e:SetWorldAngles({x=0,y=1.5708,z=0}); e:AwakePhysics(1); e:AddImpulse(-1,e:GetCenterOfMassPos(),{x=0,y=1,z=0},' + ($P.Mass * $P.RollSpeed) + '); System.LogAlways("[CHK] put on the slope")')
            $rest = Wait-Log host $restRx 30 $m
            Require ($null -ne $rest) "it came to rest: $(if ($rest) { $rest.Text })"
            Require (Wait-Still $m) "it lies still in the host's game at last"
            Pause-Game 2
            $s = @(Get-PW host $m)
            $restAt = [pscustomobject]@{ X = [double]$rest.Match.Groups[1].Value; Y = [double]$rest.Match.Groups[2].Value; Z = [double]$rest.Match.Groups[3].Value }
            $before = @($s | Where-Object { $_.No -lt $rest.No } | Select-Object -Last 8)
            $after = @($s | Where-Object { $_.No -gt $rest.No })
            $fastest = 0.0; foreach ($q in $after) { if ($q.V -gt $fastest) { $fastest = $q.V } }
            $turn = @($before | ForEach-Object { '{0:N2}' -f $_.Vy }) -join ' '
            Check $true ("the host's speed along the slope up to the first rest line: $turn (m/s, 0.1 s apart); after it fastest {0:N2} m/s" -f $fastest)
            # (how far it rolls on differs from run to run, 0.18-0.66 m: within the
            # 5 cm the server lets a thing move before it tells the games again;
            # the push below moves it in every run)
            $on = Dist $restAt $s[-1]
            Check $true ("after the first rest line it rolled on {0:N2} m ({1})" -f $on, $rest.Text)
            $w = Get-Where "rolled"
            Require ($w[0] -and $w[1]) "the barrel in both games"
            Check ((Dist $w[0] $w[1]) -lt 0.06) ("in both games at the same spot ({0:N2} m apart)" -f (Dist $w[0] $w[1]))
            $lines = @(Find-Log host $restRx $m -All).Count
            Check $true "rest lines in the host's game: $lines"
            $script:lies = $w[0]
        }
        Step "lying still it gets a push: the same spot in both games" {
            $m = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $n + '"); e:AwakePhysics(1); e:AddImpulse(-1,e:GetCenterOfMassPos(),{x=0,y=-1,z=0},' + ($P.Mass * 3) + '); System.LogAlways("[CHK] pushed")')
            Pause-Game 2
            Require (Wait-Still $m) "it lies still in the host's game at last"
            Pause-Game 2
            $w = Get-Where "pushed"
            Require ($w[0] -and $w[1]) "the barrel in both games"
            Require ((Dist $w[0] $script:lies) -gt 0.3) ("the push moved it ({0:N2} m in the host's game)" -f (Dist $w[0] $script:lies))
            Check ((Dist $w[0] $w[1]) -lt 0.06) ("in both games at the same spot ({0:N2} m apart)" -f (Dist $w[0] $w[1]))
            Send-Game host '#PW.on=false'
            Send-Game companion '#PW.on=false'
        }
    }
}
