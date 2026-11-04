# How deep must the companion's capsule be cut into the terrain before it no longer
# comes back up? Standing, really crouched, really lying, on its own game, no wreck.
# Prediction from the CLivingEntity disassembly (feet z, terrain 102.0):
#   stand comes back above 100.8, crouch above 101.1, prone above 101.6; below that it falls.
# Then the dive under the terrain: does a real crouch go past z 88 (no floor there)?
# coop_agent 0 on the companion's game: SteerInput clears the crouch key every frame
# otherwise (CoopAgent.cpp:12334-12337, PlayerInput.cpp:752 before :799). Side effect:
# no bot, no bridge (no Send-Agent while off), no 20 fps limiter, and its UpdateHost
# deletes the ready file (SetHostReady, matters only on a reconnect).
@{
    Name = "companion-pier-depth-ladder"
    Tags = @("companion", "probe")
    SummaryRu = "Насколько глубоко капсулу компаньона надо врезать в рельеф, чтобы она не вернулась наверх (стоя, присев, лёжа), и ныряние под рельефом: есть ли пол на z 88"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        HostAt = @(2401.0, 2896.0, 102.6)
        Spots = @(@(2392.0, 2946.0), @(2388.7, 2945.5))
        Stand = @(101.6, 101.3, 101.15, 101.05, 100.9, 100.75, 100.5)
        Crouch = @(101.6, 101.3, 101.2, 101.15, 101.05, 100.9, 100.6)
        Prone = @(101.8, 101.65, 101.55, 101.4, 101.25, 101.0)
        Reps = 1; After = 1.5; DiveFrom = 95.0; DiveFor = 25; DiveAt = @(2392.0, 2944.0)
    }
    Body = {
        param($P)
        function Send-Place($xy, $z) { Send-Game companion ('#local e=System.GetEntity(g_localActorId); e:SetWorldPos({x=' + $xy[0] + ',y=' + $xy[1] + ',z=' + $z + '}); e:AwakePhysics(1)') }
        function Get-OwnZ($m) {
            Send-Game companion '#local p=System.GetEntity(g_localActorId):GetWorldPos(); System.LogAlways(string.format("[CHK] its own game: at %.2f %.2f %.2f",p.x,p.y,p.z))'
            $o = Wait-Log companion '^\[CHK\] its own game: at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)' 5 $m
            if ($o) { [double]$o.Match.Groups[3].Value } else { $null }
        }
        Step "the pier cleared, the host away, the bot off" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2388,y=2944,z=102},300) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            [void](Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK)
            Send-Agent "fire hold" | Out-Null
            Send-Agent "hold" | Out-Null
            $h = $P.HostAt
            Send-Game host ('#g_gameRules.game:MovePlayer(g_localActorId,{x=' + $h[0] + ',y=' + $h[1] + ',z=' + $h[2] + '},{x=0,y=0,z=0})')
            Send-Game companion "coop_agent 0"
            Send-Game companion "coop_test_key moveforward 0"
            Start-Watch @()
        }
        Step "the ladder" {
            foreach ($stance in @("stand", "crouch", "prone")) {
                $ladder = if ($stance -eq "stand") { $P.Stand } elseif ($stance -eq "crouch") { $P.Crouch } else { $P.Prone }
                foreach ($spot in $P.Spots) { foreach ($r in 1..$P.Reps) { foreach ($z in $ladder) {
                    Send-Place $spot 102.3
                    Pause-Game 1
                    $mS = New-Mark
                    if ($stance -ne "stand") { Send-Game companion "coop_test_key $stance 1" }
                    Pause-Game 1.2
                    # (the host's watch: head above the feet, crouch < 1.25; a real stance or the try is void)
                    $w = @(Get-Watch $mS)
                    $headLow = if ($w.Count) { ($w | Measure-Object Head -Minimum).Minimum } else { 9 }
                    $mA = New-Mark
                    Send-Place $spot $z
                    Pause-Game $P.After
                    $own = Get-OwnZ $mA
                    $how = if ($null -eq $own) { "?" } elseif ($own -ge 101.85) { "back up" } elseif ($own -lt ($z - 0.25)) { "fell" } else { "stayed" }
                    Check ($stance -eq "stand" -or $headLow -lt 1.25) ("{0} at {1},{2} feet cut to {3}: {4} (z {5} after {6} s; head {7})" -f $stance, $spot[0], $spot[1], $z, $how, $own, $P.After, $headLow)
                    if ($stance -ne "stand") { Send-Game companion "coop_test_key $stance 0" }
                } } }
            }
        }
        Step "the dive: does a real crouch stop at z 88?" {
            Send-Place $P.DiveAt $P.DiveFrom
            Pause-Game 2
            $m0 = New-Mark
            $z0 = Get-OwnZ $m0
            Send-Game companion "coop_test_key crouch 1"
            Pause-Game $P.DiveFor
            $m1 = New-Mark
            $z1 = Get-OwnZ $m1
            Send-Game companion "coop_test_key crouch 0"
            Pause-Game 5
            $m2 = New-Mark
            $z2 = Get-OwnZ $m2
            $rate = if ($null -ne $z0 -and $null -ne $z1) { ($z0 - $z1) / $P.DiveFor } else { 0 }
            Check $true ("crouch {0} s: z {1} to {2} ({3:N2} m/s, expected 0.86 at 16 fps); let go, 5 s later z {4}" -f $P.DiveFor, $z0, $z1, $rate, $z2)
            Check ($null -ne $z1 -and $z1 -lt 87) ("it went past z 88, so z 88 was no floor (z {0})" -f $z1)
            Check ($null -ne $z2 -and [Math]::Abs($z2 - $z1) -lt 1) ("without the key the depth holds ({0} to {1})" -f $z1, $z2)
        }
        Stop-Watch
        Send-Place $P.Spots[0] 102.3
        Send-Game companion "coop_agent 1"
        Pause-Game 1
        Send-Agent "fire on" | Out-Null
    }
}
