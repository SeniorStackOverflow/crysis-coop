# The user's game of 2026-10-26: nothing ever took the companion up in water, and
# crouching (getting down when hurt) is diving there: it went 14 m down and drowned;
# under the map it hovered at one depth, its head under. Here, fixture harbor1025:
# in open water beside the quay (the terrain 23 m down: no "out of the world"), its
# own game puts it 8 m under. Expected before: it stays at that depth: FAIL. Fixed:
# up to the surface within seconds.
@{
    Name = "companion-water-surface"
    Tags = @("companion", "movement", "regress")
    SummaryRu = "Компаньон под водой всплывает, а не висит на глубине и не тонет"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ HostAt = @(2385.0, 2936.0, 102.6); In = @(2372.0, 2942.0, 92.0); Watch = 12; Surface = 97.5 }
    Body = {
        param($P)
        Step "the companion 8 m under the water" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2388,y=2944,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            $h = $P.HostAt; $u = $P.In
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $h[0] + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + ($h[0] + 2) + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0})')
            Pause-Game 4
            Send-Agent "hold" | Out-Null
            Pause-Game 1
            Start-Watch @()
            Pause-Game 1
            $script:m = New-Mark
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $u[0] + ',y=' + $u[1] + ',z=' + $u[2] + '})')
        }
        Step "it comes up to the surface" {
            Pause-Game $P.Watch
            Stop-Watch
            $w = @(Get-Watch $script:m)
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            $low = ($w | Measure-Object -Property Z -Minimum).Minimum
            $last = $w[-1].Z
            Check $true ("depth: lowest z {0:N1}, at the end {1:N1}" -f $low, $last)
            Require ($low -lt 95.0) ("it was put under the water (lowest z {0:N1})" -f $low)
            Check ($last -ge $P.Surface) ("at the surface at the end (z {0:N1}, at least {1})" -f $last, $P.Surface)
            Check ((Count-Log companion 'out of the world' $script:m) -eq 0) "open water is no 'out of the world'"
        }
        Send-Agent "fire on" | Out-Null
    }
}
