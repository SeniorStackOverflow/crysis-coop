# Tank joins took 43-135 s because e_time_of_day_speed changes twice a frame on the host and each change
# is a reliable message that holds back the channel's next step (2026-11-01). The A side as a player's game: no -devmode. Is there such a stream at all?
@{
    Name = "join-tod-nodev-a"
    Tags = @("diag")
    SummaryRu = "Диагностика: вход на Tank без -devmode, как было"
    Session = @{ Fixture = "new:tank"; Companion = $true; NoDevMode = $true; Env = @{ COOP_TEST_TOD_NETSYNC = "1"; COOP_TEST_CVAR_COUNT = "1"; COOP_TEST_STALL_WAIT = "280" } }
    Params = @{}
    Body = {
        param($P)
        Step "it came in, and the clock runs alike in both games" {
            Check ((Count-Log companion 'never began to load') -eq 0) "no watchdog ended a try"
            Pause-Game 20
            $m = New-Mark
            $h = Wait-Log host '^\[CoopJoin\] time of day ([\d.]+) h, speed ([\d.]+)' 15 $m
            $c = Wait-Log companion '^\[CoopJoin\] time of day ([\d.]+) h, speed ([\d.]+)' 15 $m
            Check ($h -and $c) "both games logged their clocks"
            if ($h -and $c) {
                $dh = [double]::Parse($h.Match.Groups[1].Value, [Globalization.CultureInfo]::InvariantCulture)
                $dc = [double]::Parse($c.Match.Groups[1].Value, [Globalization.CultureInfo]::InvariantCulture)
                Check ([math]::Abs($dh - $dc) -lt 0.1) ("the same hour: host {0}, its game {1}" -f $dh, $dc)
                Check ($h.Match.Groups[2].Value -eq $c.Match.Groups[2].Value) ("the same speed: host {0}, its game {1}" -f $h.Match.Groups[2].Value, $c.Match.Groups[2].Value)
            }
        }
    }
}
