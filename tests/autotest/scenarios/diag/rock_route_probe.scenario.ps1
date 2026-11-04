# Diagnosis for the user's game of 2026-11-02: which way up to the rise by Tank's AA gun the companion's body
# can walk from below the rock (2508 2665 204). The heightmap has a way of 35 degrees at most round by the
# north-east (130 m) and one of 40 degrees straight up (90 m); rocks standing on them are not in it. The
# companion is sent point by point along each ("goto"); where it gets to is logged.
@{
    Name = "rock-route-probe"
    Tags = @("diag")
    SummaryRu = "Диагностика: по каким путям тело компаньона поднимается от скалы под зениткой Tank к хосту"
    Session = @{ Fixture = "save:tank1102b"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1", "coop_checkpoints 0") }
    Params = @{
        Routes = @(
            @{ Name = "35 deg, north-east"; Points = @(@(2513,2671,208), @(2521,2679,213), @(2522,2687,212), @(2525,2689,215), @(2526,2681,219), @(2526,2665,223), @(2526,2641,219), @(2526,2617,220), @(2519,2601,220)) },
            @{ Name = "40 deg, straight up"; Points = @(@(2514,2671,210), @(2517,2669,216), @(2517,2661,218), @(2517,2653,216), @(2521,2645,215), @(2521,2629,219), @(2519,2601,220)) }
        )
        Wait = 30
    }
    Body = {
        param($P)
        $where = '#local c=System.GetEntityByName("Companion"); local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] TAG: companion at %.1f %.1f %.1f", p.x, p.y, p.z))'
        Step "the place: soldiers shot, the host up on the rise" {
            Require ($null -ne (Wait-Companion 300)) "the companion is in the game"
            Pause-Game 5
            Send-Game host '#local n=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2515,y=2640,z=215},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); n=n+1 end end; System.LogAlways("[CHK] soldiers around shot: "..n)'
            Send-Game host '#g_gameRules.game:MovePlayer(g_localActorId,{x=2519.4,y=2601.1,z=System.GetTerrainElevation({x=2519.4,y=2601.1,z=0})+0.5},{x=0,y=0,z=0})'
            Pause-Game 3
        }
        foreach ($route in $P.Routes) {
            Step ("route " + $route.Name) {
                Send-Game host '#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(c.id,{x=2508,y=2665,z=System.GetTerrainElevation({x=2508,y=2665,z=0})+0.5},{x=0,y=0,z=0})'
                Pause-Game 3
                $k = 0
                foreach ($pt in $route.Points) {
                    $k++
                    $m = New-Mark
                    Send-Agent ("goto " + $pt[0] + " " + $pt[1] + " " + $pt[2]) | Out-Null
                    $a = Wait-Log companion 'arrived: holding there' $P.Wait $m
                    $mW = New-Mark
                    Send-Game host $where.Replace("TAG", "point $k")
                    $w = Wait-Log host ('^\[CHK\] point ' + $k + ': companion at (.*)') 5 $mW
                    $events = @(Find-Log companion '^\[CoopAgent\] (no nearer|climbs|pinned|presses on|a way round to where it goes close by: none)' $m -All | Select-Object -First 3 | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
                    Check $true ("point $k ($($pt -join ' ')): " + $(if ($a) { 'reached' } else { 'NOT reached' }) + ", at " + $(if ($w) { $w.Match.Groups[1].Value } else { '?' }) + $(if ($events.Count) { '; ' + ($events -join ' | ') } else { '' }))
                }
            }
        }
    }
}
