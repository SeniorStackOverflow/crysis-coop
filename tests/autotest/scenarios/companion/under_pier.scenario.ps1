# The user's game of 2026-10-26: after hits by a burning wreck (how it got through: companion-pier-wreck-fall)
# the companion was 14 m under the terrain in the sea plane, in both games
# alike, so nothing saw it wrong: it drowned there, the host right over it. Here,
# fixture harbor1025: its own game puts it under the pier, the host on the deck.
# Expected before: it stays down there: FAIL. Fixed: within a second or two "out of
# the world (in the water under the terrain)", the host's game puts it by him.
@{
    Name = "companion-under-pier"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "Компаньон провалился под причал: через секунду-две сам возвращается к хосту, а не тонет там"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ HostAt = @(2385.0, 2936.0, 102.6); Under = @(2388.0, 2944.0, 95.0); Back = 8 }
    Body = {
        param($P)
        Step "the host on the deck, the companion under it" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2388,y=2944,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            $h = $P.HostAt; $u = $P.Under
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $h[0] + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + ($h[0] + 2) + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0})')
            Pause-Game 4
            Start-Watch @()
            Pause-Game 1
            $script:m = New-Mark
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $u[0] + ',y=' + $u[1] + ',z=' + $u[2] + '})')
        }
        Step "it comes back up by itself" {
            $out = Wait-Log companion 'out of the world \(in the water under the terrain\)' $P.Back $script:m
            Check ($null -ne $out) ("it knew: " + $(if ($out) { $out.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            $put = Wait-Log host 'Companion fell out of the world: put back' 5 $script:m
            Check ($null -ne $put) ("the host's game put it back: " + $(if ($put) { $put.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Pause-Game 4
            Stop-Watch
            $w = @(Get-Watch $script:m)
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            Check ($w[-1].Z -ge 101.0) ("on the deck at the end (z {0:N1})" -f $w[-1].Z)
            Check ((Count-Log host '^\[Coop\] (DAMAGE|HIT) player Companion by Companion ' $script:m) -eq 0) "no fall damage from it"
        }
        Send-Agent "fire on" | Out-Null
    }
}
