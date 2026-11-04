# The control of join-cycles-tank: the same on Harbor, where joins were never slow.
@{
    Name = "join-cycles-harbor"
    Tags = @("diag")
    SummaryRu = "Диагностика: компаньон много раз входит в одну игру на Harbor: сравнение с Tank"
    Session = @{ Fixture = "new:harbor"; Companion = "late"; ReadyCommands = @("coop_god 1"); Env = @{ COOP_TEST_STALL_WAIT = "280" } }
    Params = @{ Cycles = 8; Join = 320 }
    Body = {
        param($P)
        for ($i = 1; $i -le $P.Cycles; ++$i) {
            Step "join $i" {
                $m = New-Mark
                Send-Game host "coop_companion 1"
                $j = Wait-Log host 'renamed to (\$\d)?Companion' $P.Join $m
                Check ($null -ne $j) ("it came into the game: " + $(if ($j) { "yes" } else { "no, in $($P.Join) s" }))
                Pause-Game 10
                Send-Game host "coop_companion 0"
                Pause-Game 20
            }
        }
    }
}
