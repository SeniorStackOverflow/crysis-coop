# Autotest run 261025-222331 (companion-fetch-law, build c08c6e52): the host
# was put by the warehouse west of AAA_2 with g_gameRules.game:MovePlayer
# (2283, 2985, 102.5; he stands there on the floor, no fall) and did not move
# after it. The server had him there ("[CoopPos] server: Nomad=(2283,2985,103)"),
# the companion's game kept him where he had stood before the jump,
# 450 m off by the dome, for the whole test ("[CoopPos] client: ...
# Nomad=(2034,2603,108)", 19 times "Nomad 450 m off for 10 s: put next to
# him"). Traced (coop_test_physnet, run 261026-003237): the companion's game
# got the host's physics snapshot and its copy's physics went to the new spot,
# but that copy sleeps (standing still) and an entity follows its physics only
# on a physics step: the entity, all that draws it and asks where he is, stayed
# on the old spot. Where he fell after the jump (every other spot the tests
# used: 0.5 m above the ground) the copy woke and followed. Scenes and story
# scripts put the host (and soldiers) somewhere the same way.
# The server sends the snapshot by itself, also after a jump onto the floor's
# own height where nothing moves (traced, run 261026-005559). The fix
# (coop_net_follow_physics 1, client): once a snapshot has moved a copy's
# sleeping physics, its entity is put there (Actor.cpp
# CoopFollowSleepingPhysics; the snapshot reaches the physics now and then a
# frame after the read, so the copy is checked for a second).
# Here: nobody alive near the spot, the companion left by the dome, the host
# put on that spot and standing still; 8 s later the companion's game must
# show him there. The _unfixed variant turns the fix off and is expected to
# show the old place (proof the test makes it happen).
@{
    Name = "host-jump-sync"
    Tags = @("diag", "regress", "companion")
    SummaryRu = "Хоста перенесли (MovePlayer) туда, где он стоит не падая: игра компаньона сразу видит его на новом месте (раньше видела на старом, в 450 м, весь тест)"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Fix = 1; Spot = @(2283, 2985, 102.5); Clear = @(2285.3, 2924.1, 400); Near = 3.0; Stale = 50.0 }
    Body = {
        param($P)
        function Get-D3($a, $b) { [Math]::Sqrt([Math]::Pow($a[0] - $b[0], 2) + [Math]::Pow($a[1] - $b[1], 2) + [Math]::Pow($a[2] - $b[2], 2)) }
        function Get-Xyz($L) { if ($L) { @([double]$L.Match.Groups[1].Value, [double]$L.Match.Groups[2].Value, [double]$L.Match.Groups[3].Value) } else { $null } }
        function Show-Xyz($v) { if ($v) { "{0:N2} {1:N2} {2:N2}" -f $v[0], $v[1], $v[2] } else { 'none' } }
        $rxHere = '^\[CHK\] host here (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) fly=(\d)'
        $rxSeen = '^\[CHK\] host seen at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)'
        function Get-HostHere {
            $m = New-Mark
            Send-Game host '#local p=System.GetEntity(g_localActorId):GetWorldPos(); System.LogAlways(string.format("[CHK] host here %.2f %.2f %.2f fly=%d",p.x,p.y,p.z,g_localActor.actor:IsFlying() and 1 or 0))'
            return Wait-Log host $rxHere 5 $m
        }
        function Get-HostSeen {
            $m = New-Mark
            Send-Game companion '#local e=System.GetEntityByName("Nomad"); local p=e and e:GetWorldPos(); if p then System.LogAlways(string.format("[CHK] host seen at %.2f %.2f %.2f",p.x,p.y,p.z)) else System.LogAlways("[CHK] host seen nowhere") end'
            return Wait-Log companion $rxSeen 10 $m
        }

        Step "nobody alive near the spot; where both games have the host" {
            Send-Game host "coop_god 1"
            Pause-Game 8
            # (the companion holds by the dome: once its game sees the host 456 m off it catches up, and
            # where it lands next to him nudges him - his own physics moves, no test of the jump then)
            Send-Agent "hold" | Out-Null
            $c = $P.Clear
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=' + $c[0] + ',y=' + $c[1] + ',z=102},' + $c[2] + ') or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Pause-Game 3
            $h0 = Get-Xyz (Get-HostHere)
            $s0 = Get-Xyz (Get-HostSeen)
            Require ($h0 -and $s0) "both games answer where the host is"
            Require ((Get-D3 $h0 $s0) -lt $P.Near) ("before the jump the companion's game has the host where he is ({0:N1} m apart: host {1}, seen {2})" -f (Get-D3 $h0 $s0), (Show-Xyz $h0), (Show-Xyz $s0))
            $script:h0 = $h0
        }
        Step "the host put on the spot (the companion's coop_net_follow_physics $($P.Fix)), standing still there" {
            Send-Game companion "coop_net_follow_physics $($P.Fix)"
            # (the host's physics aspect as each game writes/reads it, and where entity and physics are: [CoopPhysNet])
            Send-Game host "coop_test_physnet Nomad"
            Send-Game companion "coop_test_physnet Nomad"
            Pause-Game 3
            $s = $P.Spot
            $script:mJ = New-Mark
            Send-Game host ("#g_gameRules.game:MovePlayer(g_localActorId,{x=$($s[0]),y=$($s[1]),z=$($s[2])},{x=0,y=0,z=0}); System.LogAlways(""[CHK] jumped"")")
            Require ($null -ne (Wait-Log host '^\[CHK\] jumped' 5 $script:mJ)) "the host put there"
            Pause-Game 2
            $script:h1 = Get-Xyz (Get-HostHere)
            Pause-Game 6
            $script:h2l = Get-HostHere
            $script:h2 = Get-Xyz $script:h2l
            $script:seen = Get-Xyz (Get-HostSeen)
            Require ($script:h1 -and $script:h2 -and $script:seen) "both games answer where the host is"
            Require ((Get-D3 $script:h1 @($s[0], $s[1], $script:h1[2])) -lt 1.0) ("the host is on the spot: {0}" -f (Show-Xyz $script:h1))
            # (a host whose physics moves after the jump - a fall, a push - is sent by the engine anyway: no test of this)
            $still = Get-D3 $script:h1 $script:h2
            Require ($still -lt 0.3) ("he stood still there from 2 s to 8 s after the jump ({0:N2} m; {1} -> {2}, {3})" -f $still, (Show-Xyz $script:h1), (Show-Xyz $script:h2), ($script:h2l.Text -replace '^.* fly=', 'flying='))
        }
        Step "the companion's game" {
            $d = Get-D3 $script:h2 $script:seen
            $dOld = Get-D3 $script:h0 $script:seen
            $pos = @(Find-Log companion '^\[CoopPos\] client:.* Nomad=\((-?\d+),(-?\d+),(-?\d+)\)' $script:mJ -All) | Select-Object -Last 1
            Check $true ("the host's own game: {0}; the companion's game: {1} ({2:N1} m from him, {3:N1} m from where he was before the jump){4}" -f (Show-Xyz $script:h2), (Show-Xyz $script:seen), $d, $dOld,
                $(if ($pos) { "; " + ($pos.Text -replace '^\[CoopPos\] ', '') } else { "" }))
            if ($P.Fix) {
                $follow = Find-Log companion '^\[CoopNet\] Nomad put (\d+) m away by the server' $script:mJ
                Check ($null -ne $follow) ("the companion's game moved its copy of him to where its physics is" + $(if ($follow) { ": " + ($follow.Text -replace '^\[CoopNet\] ', '') } else { " (no [CoopNet] line)" }))
                Check ($d -lt $P.Near) ("8 s after the jump the companion's game has the host where he is ({0:N1} m off, at most {1})" -f $d, $P.Near)
            } else {
                Check ($d -gt $P.Stale -and $dOld -lt $P.Near) ("without the fix the companion's game kept the host where he was before the jump ({0:N1} m off him, {1:N1} m from the old place)" -f $d, $dOld)
            }
        }
    }
}
