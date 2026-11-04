# 2026-11-04, run39's regression (companion-revives-far, 2 of 2 runs): right after it revived
# the host it went "to pick up the Shotgun (1 m, at ... 210.2)" - the host's new shotgun, at
# his head: the server gives the revived host his inventory, and each new item comes to the
# companion's game first with no owner where he stands, his pick-up of it a moment later. One
# of the two runs crashed as its hand came back. Here as companion-revives-far, then 15 s
# more: no reach for an item lying within 2.5 m of the host's place in the first seconds
# after the revive (the loot must lie with no owner 1.5 s first), no crash. The A side
# (revives-far-loot-a, COOP_TEST_OLD_LOOT=1) takes loot at once, as before.
@{
    Name = "revives-far-loot-a"
    Tags = @("companion", "revive")
    SummaryRu = "(A: старое правило добычи) Компаньон поднимает хоста за 190 м: после этого не тянется к оружию, которое сервер выдаёт хосту (оно на миг 'ничьё' у хоста)"
    Session = @{ Fixture = "new:rescue"; Companion = $true; Env = @{ COOP_TEST_OLD_LOOT = "1" } }
    Params = @{ Watch = 150; After = 15 }
    Body = {
        param($P)
        $where = '#local c=System.GetEntityByName("Companion"); local n=System.GetEntityByName("Nomad"); local function f(e) if not e then return "-" end local p=e:GetWorldPos(); return string.format("%.1f %.1f %.1f hp %d", p.x, p.y, p.z, e.actor:GetHealth()) end; local d=(c and n) and math.floor(c:GetDistance(n.id)) or -1; System.LogAlways("[CHK] TAG: companion "..f(c).." host "..f(n).." apart "..d.." m")'
        Step "place them 190 m apart, the host down" {
            Pause-Game 8
            Send-Game host '#local n=0; for _,e in ipairs(System.GetEntitiesInSphere({x=1710,y=1890,z=200},320) or {}) do if e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 then g_gameRules:CreateHit(e.id,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); n=n+1 end end; System.LogAlways("[CHK] soldiers around shot: "..n)'
            Send-Game host "coop_god 0"
            Send-Game host '#local c=System.GetEntityByName("Companion"); g_gameRules.game:MovePlayer(c.id, {x=1678,y=1805,z=System.GetTerrainElevation({x=1678,y=1805,z=0})+1}, {x=0,y=0,z=0}); g_gameRules.game:MovePlayer(g_localActorId, {x=1737,y=1981,z=System.GetTerrainElevation({x=1737,y=1981,z=0})+1}, {x=0,y=0,z=0}); g_gameRules:CreateHit(g_localActorId,g_localActorId,g_localActorId,9000,nil,nil,nil,"bullet"); System.LogAlways("[CHK] placed as in the user game, the host is down")'
            Pause-Game 1
            Send-Game host $where.Replace("TAG", "host down")
            $h = Find-Log host '^\[CHK\] host down: .* apart (-?\d+) m' -Last
            Require ($h -and [int]$h.Match.Groups[1].Value -ge 150) "the host is down $(if ($h) { $h.Match.Groups[1].Value } else { '?' }) m from the companion"
        }
        Step "the companion comes, revives him, and leaves his things alone" {
            $m = New-Mark
            $up = Wait-Log host 'revived Nomad|Nomad revived' $P.Watch $m
            Require ($null -ne $up) ("the companion revived the host within $($P.Watch) s" + $(if ($up) { ": $($up.Text)" } else { "" }))
            $mUp = New-Mark
            Pause-Game $P.After
            Send-Game host $where.Replace("TAG", "at the end")
            $end = Wait-Log host '^\[CHK\] at the end: companion .* host (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) hp' 5 $mUp
            $hx = if ($end) { [double]$end.Match.Groups[1].Value } else { 1737.0 }
            $hy = if ($end) { [double]$end.Match.Groups[2].Value } else { 1981.0 }
            # what it went for after the revive (its own log: "goes to pick up the X (d m, at x y z)")
            $loot = @(Find-Log companion '^\[CoopAgent\] goes to pick up the (\S+) \((\d+) m, at (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)\)' $m -All)
            $atHim = @($loot | Where-Object { [Math]::Sqrt([Math]::Pow([double]$_.Match.Groups[3].Value - $hx, 2) + [Math]::Pow([double]$_.Match.Groups[4].Value - $hy, 2)) -lt 2.5 })
            $gone = @(Find-Log companion '^\[Coop\] the main hand''s item \d+ is gone' $m -All)
            $crash = Count-Log companion 'CRASH DETECTED' $m
            $mC = New-Mark
            Send-Game companion '#System.LogAlways("[CHK] its game goes on")'
            $alive = Wait-Log companion '^\[CHK\] its game goes on' 8 $mC
            Check $true ("after the revive it went for: " + $(if ($loot.Count) { ($loot | ForEach-Object { $_.Text -replace '^\[CoopAgent\] ', '' }) -join ' | ' } else { 'nothing' }) + "; main-hand item gone lines: $($gone.Count)")
            Check ($atHim.Count -eq 0) "no reach for a thing at the host's place ($($atHim.Count))"
            Check ($crash -eq 0 -and $null -ne $alive) "its game did not crash (crash lines $crash, answers after: $($null -ne $alive))"
        }
    }
}
