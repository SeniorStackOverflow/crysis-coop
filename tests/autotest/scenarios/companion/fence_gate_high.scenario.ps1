# The vault over a fence (companion-fence-gate) with the one it follows higher up
# beyond it, on ground that rises or on a wreck here: the look for a bank to climb,
# first in the frame, spent the timer the look for a fence waits on, every time,
# whenever the goal is more than a metre up and under 15 m off (the review). Here,
# fixture harbor1025: the host on a burnt-out car 9 m past the closed gate (one it does
# not climb after him: the plain follow). Expected before: no climb, it presses the
# gate till it is put next to him: FAIL. Fixed: over the gate.
@{
    Name = "companion-fence-gate-high"
    Tags = @("companion", "movement", "regress")
    SummaryRu = "Хост за воротами стоит выше (на сгоревшей машине): компаньон всё равно перепрыгивает ворота"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ From = @(2405.0, 3024.0); CarAt = @(2405.0, 3036.0); Car = "Land.Asian_LTV4"; Watch = 18; GateY = 3027.3 }
    Body = {
        param($P)
        Step "the companion south of the gate, the host on a car north of it" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2405,y=3030,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "hold" | Out-Null
            Send-Agent "fire hold" | Out-Null
            $a = $P.CarAt; $c = $P.From
            Send-Game host ('#local v=System.GetEntityByName("' + $P.Car + '"); local p={x=' + $a[0] + ',y=' + $a[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+0.8; v:SetWorldPos(p); v:AwakePhysics(1)')
            Pause-Game 3
            Send-Game host ('#local c=System.GetEntityByName("Companion"); local function g(x,y) return {x=x,y=y,z=System.GetTerrainElevation({x=x,y=y,z=0})+0.4} end; local v=System.GetEntityByName("' + $P.Car + '"); local mn,mx=v:GetLocalBBox(); local p=v:GetWorldPos(); g_gameRules.game:MovePlayer(g_localActorId,{x=p.x,y=p.y,z=p.z+mx.z+0.3},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,g(' + $c[0] + ',' + $c[1] + '),{x=0,y=0,z=0})')
            Pause-Game 1
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=System.GetTerrainElevation({x=' + $c[0] + ',y=' + $c[1] + ',z=0})+0.4})')
            Pause-Game 1
            Send-Agent "hold" | Out-Null
            Pause-Game 3
            Start-Watch @()
            Pause-Game 1
            $w = @(Get-Watch $null)
            Require ($w.Count -ge 1 -and $w[-1].Y -lt $P.GateY) ("south of the gate ({0:N1})" -f $(if ($w.Count) { $w[-1].Y } else { 0 }))
            $mH = New-Mark
            Send-Game host '#local p=g_localActor:GetWorldPos(); System.LogAlways(string.format("[CHK] the host %.1f m over the ground at z %.1f",p.z-System.GetTerrainElevation(p),p.z))'
            $h = Wait-Log host '^\[CHK\] the host (-?[\d.]+) m over' 10 $mH
            Require ($h -and [double]$h.Match.Groups[1].Value -ge 1.2) ("the host higher up: " + $(if ($h) { $h.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
        Step "it follows the host over the gate" {
            $m = New-Mark
            Send-Agent "free" | Out-Null
            Pause-Game $P.Watch
            Stop-Watch
            $climb = Find-Log companion 'climbs [\d.]+ m \(over what is in the way\)' $m
            $done = Find-Log companion 'over the [\d.]+ m in the way after (\d+) jump' $m
            $put = Find-Log companion 'put next to him' $m
            $caught = Find-Log host 'Companion caught up with Nomad' $m
            Check ($null -ne $climb) ("it went for it: " + $(if ($climb) { $climb.Text -replace '^\[CoopAgent\] ', '' } else { 'no climb' }))
            Check ($null -ne $done) ("over: " + $(if ($done) { $done.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Check ($null -eq $put -and $null -eq $caught) "not put next to him"
        }
        Send-Agent "fire on" | Out-Null
    }
}
