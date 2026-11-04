# The user's game of 2026-10-26: at the end of Assault the host jumped over the
# harbour's closed gate (HarborGate_Strickland, 2.9 m high, 15 cm thick, the fence
# on both sides, the only opening by a switch). The companion pressed against it
# 20 s, then was put next to him: all its climbs are for getting UP onto something.
# Here, fixture harbor1025: the companion south of the gate, the host north of it,
# walking about 25 m off (as he did: no stall stage ever fires). Expected before:
# no climb, "put next to him" after 20 s: FAIL. Fixed: "climbs ... over what is in
# the way", on the far side on its own, a jump or two.
@{
    Name = "companion-fence-gate"
    Tags = @("companion", "movement", "regress")
    SummaryRu = "Компаньон перепрыгивает закрытые ворота порта (2.9 м) вслед за хостом сам, а не упирается и не телепортируется"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ From = @(2405.0, 3024.0); HostAt = @(2405.0, 3050.0); Swing = 3.0; Watch = 18; GateY = 3027.3; Within = 16 }
    Body = {
        param($P)
        Step "the companion south of the gate, the host north of it" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2405,y=3030,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "hold" | Out-Null
            Send-Agent "fire hold" | Out-Null
            $c = $P.From; $h = $P.HostAt
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; g_gameRules.game:MovePlayer(g_localActorId,g(' + $h[0] + ',' + $h[1] + '),{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0}); System.LogAlways("[CHK] players placed")')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            Pause-Game 1
            Send-Agent "hold" | Out-Null
            Pause-Game 3
            Start-Watch @()
            Pause-Game 1
            $w = @(Get-Watch $null)
            Require ($w.Count -ge 1 -and $w[-1].Y -lt $P.GateY) ("south of the gate ({0:N1})" -f $(if ($w.Count) { $w[-1].Y } else { 0 }))
        }
        Step "it follows the host, walking on, over the gate" {
            $m = New-Mark
            Send-Agent "free" | Out-Null
            $end = (Get-Date).AddSeconds($P.Watch)
            $side = 1
            $h = $P.HostAt
            while ((Get-Date) -lt $end) {
                $x = $h[0] + $side * $P.Swing
                Send-Game host ('#g_gameRules.game:MovePlayer(g_localActorId,{x=' + $x + ',y=' + $h[1] + ',z=System.GetTerrainElevation({x=' + $x + ',y=' + $h[1] + ',z=0})+0.4},{x=0,y=0,z=0})')
                $side = -$side
                Pause-Game 1.5
            }
            Stop-Watch
            $w = @(Get-Watch $m)
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            $t0 = $w[0].T
            $over = @($w | Where-Object { $_.Y -gt ($P.GateY + 1.0) -and $_.Z -lt 104.0 } | Select-Object -First 1)
            $at = if ($over.Count) { $over[0].T - $t0 } else { -1 }
            $climb = Find-Log companion 'climbs [\d.]+ m \(over what is in the way\)' $m
            $done = Find-Log companion 'over the [\d.]+ m in the way after (\d+) jump' $m
            $put = Find-Log companion 'put next to him' $m
            $caught = Find-Log host 'Companion caught up with Nomad' $m
            Check ($null -ne $climb) ("it went for it: " + $(if ($climb) { $climb.Text -replace '^\[CoopAgent\] ', '' } else { 'no climb' }))
            Check ($null -ne $done) ("over: " + $(if ($done) { $done.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Check ($at -ge 0 -and $at -le $P.Within) ("on the far side on the ground after {0:N1} s (at most {1})" -f $at, $P.Within)
            Check ($null -eq $put -and $null -eq $caught) "not put next to him"
            Check $true ("landing damage lines: " + (Count-Log host 'DAMAGE player Companion by Companion' $m))
        }
        Send-Agent "fire on" | Out-Null
    }
}
