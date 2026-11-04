# The user's game of 2026-10-26 (Harbor, the second warehouse; companion.log
# 1940-2025, Game.log 2357-2416): hurt by Second_Warehouse_1 5-10 m off, it fell
# back to the raised walkway along the warehouse's west side and crouched behind
# its railing - a ray proxy of mat_metal_RayProxy, pierceability 11 (a round's is
# 7: the rounds fly through it; diag-probe-rail-shape: x 2380.6, y 2985.4-3009.4,
# 103.6-104.5+, the walkway's floor 103.5, the warehouse's 102.9). To its rays the
# railing was a wall: "hidden" there, it took 25 hits through it and went down;
# its own shots were held "something in the way" 83 frames. The user: it hid
# from the bullets behind the railing, which they go through.
# Here: one soldier on the warehouse floor west of the walkway, the companion on
# the floor by the walkway where it was hurt (2378 3010), its suit's energy low
# (the armor goes at the first hits, as in that game). Expected on the dev
# build: back to the walkway behind the railing, many hits there, few or no
# shots that hit him: FAIL. Fixed: no cover behind the railing (it goes
# elsewhere or fights him through it): PASS.
@{
    Name = "companion-railing-cover"
    Tags = @("companion", "combat", "tactics", "regress")
    SummaryRu = "Компаньон на мостках склада за перилами, которые пробивают пули (как в игре 26.10): не прячется за ними, а уходит в настоящее укрытие или стреляет сквозь них"
    Session = @{ Fixture = "save:harbor1025"; Campaign = "56c79107e0d7a6ff"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{
        Foe = "Second_Warehouse_1"; FoeAt = @(2372.0, 3006.0, 102.9); CompanionAt = @(2378.0, 3010.0, 102.9); HostAt = @(2386.0, 3016.0, 102.9); Walkway = @(2382.0, 3008.0, 103.5)
        Watch = 45; Energy = 45; RailX = 2380.6; MaxHitsBehind = 2
        # (he lasts the fight: one head shot ended it at once, nothing to see)
        FoeHealth = 30000
    }
    Body = {
        param($P)
        $f = $P.FoeAt; $c = $P.CompanionAt; $h = $P.HostAt
        Step "the warehouse: one soldier, the companion behind the railing" {
            Send-Game host "coop_god 1"
            Pause-Game 6
            $mK = New-Mark
            Send-Game host ('#local keep=System.GetEntityByName("' + $P.Foe + '"); local k=0; for _,e in ipairs(System.GetEntitiesInSphere({x=2380,y=3000,z=103},400) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and (not keep or e.id~=keep.id) then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); k=k+1 end end; System.LogAlways("[CHK] others shot: "..k)')
            $k = Wait-Log host '^\[CHK\] others shot: (\d+)' 10 $mK
            Check $true $(if ($k) { $k.Text -replace '^\[CHK\] ', '' } else { 'no line' })
            Send-Agent "hold" | Out-Null
            # (the soldier: woken as the level does it, then where the user's
            # stood, lasting the fight; the players: the host out of his sight
            # east of the walkway)
            $mP = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Foe + '"); if e and e.actor:GetHealth()>0 then if e:IsHidden() then e:Event_Enable() end; e:SetWorldPos({x=' + $f[0] + ',y=' + $f[1] + ',z=' + ($f[2] + 0.3) + '}); pcall(function() e.actor:SetMaxHealth(' + $P.FoeHealth + '); e.actor:SetHealth(' + $P.FoeHealth + ') end); System.LogAlways("[CHK] foe placed, health "..e.actor:GetHealth()) end')
            Require ($null -ne (Wait-Log host '^\[CHK\] foe placed' 10 $mP)) "the soldier is there"
            Send-Game host ('#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(g_localActorId,{x=' + $h[0] + ',y=' + $h[1] + ',z=' + ($h[2] + 0.3) + '},{x=0,y=0,z=0}); g_gameRules.game:MovePlayer(c.id,{x=' + $c[0] + ',y=' + $c[1] + ',z=' + ($c[2] + 0.3) + '},{x=0,y=0,z=0}); System.LogAlways("[CHK] players placed")')
            Pause-Game 1
            # (the server's move does not move a client's own player: it moves itself)
            Send-Game companion ('#System.GetEntity(g_localActorId):SetWorldPos({x=' + $c[0] + ',y=' + $c[1] + ',z=' + ($c[2] + 0.3) + '})')
            Pause-Game 2
            # what is between him and a crouching head on the walkway where it fell
            # back to (the railing: rounds through)
            $wk = $P.Walkway
            Send-Game host ("coop_test_rays " + $f[0] + " " + $f[1] + " " + ($f[2] + 1.6) + " " + $wk[0] + " " + $wk[1] + " " + ($wk[2] + 1.0))
            Pause-Game 1
            $rails = @(Find-Log host '^\[CoopTest\] ray hit .*RayProxy' $mP -All)
            Require ($rails.Count -ge 1) ("the railing is between them (" + $(if ($rails.Count) { $rails[0].Text -replace '^\[CoopTest\] ', '' } else { 'no RayProxy hit' }) + ")")
            Send-Game companion ('#pcall(function() System.GetEntity(g_localActorId).actor:SetNanoSuitEnergy(' + $P.Energy + ') end)')
            Send-Game companion "coop_test_shottrace 1"
            Start-Watch @($P.Foe)
            $script:rcMark = New-Mark
            Send-Agent "free" | Out-Null
            # (the companion takes damage, the host none)
            Send-Game host "coop_god 2"
        }
        Step "the fight at the railing" {
            $m = $script:rcMark
            $end = (Get-Date).AddSeconds($P.Watch)
            while ((Get-Date) -lt $end) {
                Pause-Game 2
                if (Find-Log host ('\] HIT ' + $P.Foe + ' by \S+ .*KILLED|^\[Coop\] Companion is down') $m) { Pause-Game 2; break }
            }
            Send-Game host "coop_god 1"
            Stop-Watch
            $w = @(Get-Watch $m)
            $dmg = @(Find-Log host ('^\[Coop\] DAMAGE player Companion by ' + $P.Foe + ' ') $m -All)
            # hits taken behind the railing (east of it, within 2 m, on the walkway)
            $behind = 0
            foreach ($d in $dmg) {
                $s = @($w | Where-Object { $_.No -lt $d.No } | Select-Object -Last 1)
                if ($s.Count -and $s[0].X -gt $P.RailX -and $s[0].X -lt $P.RailX + 2.0 -and $s[0].Z -gt $P.Walkway[2] - 0.3) { $behind++ }
            }
            $hits = Count-Log host ('\] HIT ' + $P.Foe + ' by Companion ') $m
            $killed = $null -ne (Find-Log host ('\] HIT ' + $P.Foe + ' by Companion .*KILLED') $m)
            $down = $null -ne (Find-Log host '^\[Coop\] Companion is down' $m)
            $covers = @(Find-Log host '^\[CoopAgent\] cover for Companion from (.*)' $m -All | ForEach-Object { $_.Match.Groups[1].Value })
            $falls = @(Find-Log companion '^\[CoopAgent\] (hurt \(.*|shot in cover.*|cannot get to its cover.*|gets down where.*|lies down.*)' $m -All | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' })
            $blocked = @(Find-Log companion "^\[CoopAgent\] (the gun's line at|on foot at) .*blocked.*" $m -All)
            $byRail = @($blocked | Where-Object { $_.Text -match 'RayProxy|something static' }).Count
            $held = @(Find-Log companion '^\[CoopAgent\] the last minute: .*no shot: (\d+) frames something in the way' $m -All | ForEach-Object { [int]$_.Match.Groups[1].Value })
            Check $true ("hits taken {0} ({1} behind the railing), its hits on him {2}{3}, down {4}; blocked-line traces {5} ({6} static or the railing); 'something in the way' {7}" -f $dmg.Count, $behind, $hits, $(if ($killed) { ', killed' } else { '' }), $down, $blocked.Count, $byRail, ($held -join ','))
            Check $true ("covers named: " + $(if ($covers.Count) { ($covers | Select-Object -First 5) -join ' | ' } else { 'none' }))
            Check $true ("its moves: " + $(if ($falls.Count) { ($falls | Select-Object -First 6) -join ' | ' } else { 'none' }))
            Require ($w.Count -ge 6) "the watch ran ($($w.Count) samples)"
            Check ($behind -le $P.MaxHitsBehind) "at most $($P.MaxHitsBehind) hits taken behind the railing ($behind)"
            # (a soldier who lasts the fight: down or not says little of the railing)
            Check $true "down: $down"
        }
    }
}
