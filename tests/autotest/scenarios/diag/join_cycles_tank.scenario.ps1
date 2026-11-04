# In run 261101-114605 the joins early in the game passed the 45 s watchdog, from minute 6 on nearly
# none did. Is a join slower the longer the host has played? One game, the companion in and out many
# times, a watchdog of 280 s, the channel's states logged ([CoopJoin]). Control: join-cycles-harbor.
@{
    Name = "join-cycles-tank"
    Tags = @("diag")
    SummaryRu = "Диагностика: компаньон много раз входит в одну игру на Tank: становится ли вход медленнее со временем"
    Session = @{ Fixture = "new:tank"; Companion = "late"; ReadyCommands = @("coop_god 1"); Env = @{ COOP_TEST_STALL_WAIT = "280" } }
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
