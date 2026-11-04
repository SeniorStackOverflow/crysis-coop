# The user's game of 2026-10-25 (Harbor, companion.log 1733-1769, 2328-2354,
# 3071-3098): 3 of 6 times the companion switched its suit to strength just
# before it got into the host's vehicle. Next to the car with the host seated
# it asked for the seat and walked on to the host meanwhile (the request goes
# once in 4 s, the seat takes a moment), took the car's top for a ledge and
# armed a strength jump onto it ("climbs 2.2 m ... with the strength").
# Here, on a copy of that campaign: two LTVs side by side, both in the first;
# the host gets out and straight into the other one, three times: the
# companion has just asked to get out, its next request waits, it walks to
# him seated in the other car. Expected on 0.11.47: a climb onto the car
# and/or the strength mode now and then: FAIL. Fixed: neither, in armor: PASS.
@{
    Name = "companion-board-armor"
    Tags = @("companion", "vehicle", "suit", "regress")
    SummaryRu = "Компаньон пересаживается за хостом из машины в машину (Harbor, как в игре 25.10): без режима силы и без прыжка на машину"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ CarA = "Land.Asian_LTV1"; CarB = "Land.Asian_LTV2"; At = @(2016, 2751); Rounds = 3 }
    Body = {
        param($P)
        $a = $P.CarA
        $b = $P.CarB
        Step "two cars side by side, nobody else about" {
            Send-Game host "coop_god 1"
            Send-Game host "v_goliathMode 1"
            Pause-Game 8
            $mK = New-Mark
            Send-Game host ('#local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=' + $P.At[0] + ',y=' + $P.At[1] + ',z=104},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            $mC = New-Mark
            Send-Game host ('#local p={x=' + $P.At[0] + ',y=' + $P.At[1] + ',z=0}; p.z=System.GetTerrainElevation(p)+1.2; local a=System.GetEntityByName("' + $a + '"); local b=System.GetEntityByName("' + $b + '"); a:SetWorldPos(p); a:SetAngles({x=0,y=0,z=0}); b:SetWorldPos({x=p.x+4.5,y=p.y,z=System.GetTerrainElevation({x=p.x+4.5,y=p.y,z=0})+1.2}); b:SetAngles({x=0,y=0,z=0}); g_gameRules.game:MovePlayer(g_localActorId,{x=p.x-3,y=p.y,z=p.z},{x=0,y=0,z=0}); System.LogAlways("[CHK] the cars placed")')
            Require ($null -ne (Wait-Log host '^\[CHK\] the cars placed' 5 $mC)) "the two cars are side by side"
            Pause-Game 6
            $m = New-Mark
            Send-Game host "coop_test_enter $a 1"
            Require ($null -ne (Wait-Log host 'Companion entered vehicle' 90 $m)) "both in the first car"
            Pause-Game 3
        }
        $script:baRounds = @()
        for ($r = 1; $r -le $P.Rounds; $r++) {
            $from = if ($r % 2) { $a } else { $b }
            $to = if ($r % 2) { $b } else { $a }
            Step "round ${r}: the host from $from straight into $to" {
                $m = New-Mark
                Send-Game host "coop_test_enter out"
                Pause-Game 1
                Send-Game host "coop_test_enter $to 1"
                $in = Wait-Log host ('Companion entered vehicle ' + [regex]::Escape($to)) 45 $m
                Check ($null -ne $in) "the companion followed him into $to"
                $script:baRounds += , @($m, $in)
                Pause-Game 4
            }
        }
        Step "on the way to the other car: no strength mode, no climb onto it" {
            $strength = @()
            $climbs = @()
            foreach ($rd in $script:baRounds) {
                $strength += @(Find-Log companion 'suit: \w+ -> strength' $rd[0] -All)
                $climbs += @(Find-Log companion 'climbs [\d.]+ m' $rd[0] -All)
            }
            $boarding = @(Find-Log companion 'suit: .*getting into a vehicle' $script:baRounds[0][0] -All)
            Check $true ("armor while boarding (switches with that reason): $($boarding.Count)")
            Check ($strength.Count -eq 0) ("no strength mode ($($strength.Count)" + $(if ($strength.Count) { ": " + $strength[0].Text } else { "" }) + ")")
            Check ($climbs.Count -eq 0) ("no climb onto the car ($($climbs.Count)" + $(if ($climbs.Count) { ": " + $climbs[0].Text } else { "" }) + ")")
        }
    }
}
