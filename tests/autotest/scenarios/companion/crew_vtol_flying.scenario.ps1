# Ascension again (see companion-crew-vtol), but the usual way round: the host is in
# the air long before a companion's game has come in. Put next to the VTOL and in half
# a second later it was tens of metres behind it, three times, and then in from afar:
# the body put into the vehicle from afar threw vehicles before (0.11.6), and a game
# that never saw itself get in gets taken out of the seat again (the review). Here, a
# late companion, the host flying on from before it joins: it is seated at the gun,
# stays there, its own game has it so, and the flight goes on undisturbed.
@{
    Name = "companion-crew-vtol-flying"
    Tags = @("companion", "vehicle")
    SummaryRu = "Вознесение: компаньон входит, когда VTOL уже летит: садится за пушку на ходу, полёт не сбивается"
    Session = @{ Fixture = "new:ascension"; Companion = "late"; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "Player_VTOL"; Crew = "AB1_Player_VTOL_Squad7"; Board = 240; Fly = 90; Weave = 12 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "the host in the VTOL, the companion on its way" {
            Require ($null -ne (Wait-Log host "Nomad entered vehicle $v" $P.Board)) "the host is in the VTOL"
            Pause-Game 3
            $m = New-Mark
            Send-Game host "coop_companion 1"
            Require ($null -ne (Wait-Log companion 'its level loads' 150 $m)) "its game connects"
            Send-Game host "v_goliathMode 1"
            # (high over the mountains: nothing to fly into, and it keeps flying)
            Send-Game host ('#local c=System.GetEntityByName("' + $v + '"); local p=c:GetWorldPos(); c:SetWorldPos({x=p.x,y=p.y,z=System.GetTerrainElevation(p)+300})')
            Send-Game host "coop_vehtest $($P.Fly) $($P.Weave)"
            $script:flying = New-Mark
        }
        Step "it takes the gun in the air" {
            $j = Wait-Companion 120 $script:flying
            Require ($null -ne $j) "the companion is in the game"
            $in = Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') 60 $script:flying
            Check ($null -ne $in) "it took the gun"
            Require ($null -ne $in) "it is at the gun"
            $before = @(Find-Log host '\[CoopVehTest\] speed=([\d.]+)' $script:flying -All | Where-Object { $_.No -lt $in.No })
            $speed = if ($before.Count) { [double]$before[-1].Match.Groups[1].Value } else { 0.0 }
            Require ($speed -ge 15) ("the VTOL flying as it got in ({0:N1} m/s)" -f $speed)
            $script:seated = New-Mark
            Pause-Game 20
        }
        Step "it stays there, in its own game too" {
            Check ((Count-Log host 'Companion left vehicle' $script:seated) -eq 0) "still at the gun"
            Check ((Count-Log host 'sat in .* here, walks' $script:flying) -eq 0) "its own game saw it get in: never taken out of the seat again"
            $seat = Wait-Log companion ('in ' + $v + ': seat gunner \(gunner 1, driver 0, transition 0, gun 1\)') 20 $script:flying
            Check ($null -ne $seat) ("its own game has it seated at the gun: " + $(if ($seat) { $seat.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Check ((Count-Log host ([regex]::Escape($P.Crew) + ' makes room for the companion')) -ge 1) "the story's pilot made room"
            Check ((Count-Log host 'DAMAGE player Companion by Companion') -eq 0) "no fall hurt it"
            Check ((Count-Log companion 'out of the world') -eq 0) "never out of the world"
            $speeds = @(Find-Log host '\[CoopVehTest\] speed=([\d.]+) pos=\((-?\d+),(-?\d+),(-?\d+)\)' $script:flying -All)
            $jump = 0.0
            for ($i = 1; $i -lt $speeds.Count; $i++) {
                $a = $speeds[$i - 1].Match.Groups; $b = $speeds[$i].Match.Groups
                $d = [Math]::Sqrt([Math]::Pow([double]$b[2].Value - [double]$a[2].Value, 2) + [Math]::Pow([double]$b[3].Value - [double]$a[3].Value, 2) + [Math]::Pow([double]$b[4].Value - [double]$a[4].Value, 2))
                if ($d -gt $jump) { $jump = $d }
            }
            Check $true ("{0} flight lines, the longest step between two of them {1:N0} m" -f $speeds.Count, $jump)
            Check ($speeds.Count -ge 5 -and $jump -lt 150) ("the flight went on undisturbed ({0:N0} m at most between two lines)" -f $jump)
        }
    }
}
