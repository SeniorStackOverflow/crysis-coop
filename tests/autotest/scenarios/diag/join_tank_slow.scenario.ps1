# A join on Tank stalls at the 45 s watchdog (18 of 52 first tries, 4 of 4 in run 261101-113601): slow
# or stuck? Here it is given 280 s and every state of the channel on both sides is logged ([CoopJoin]).
@{
    Name = "join-tank-slow"
    Tags = @("diag")
    SummaryRu = "Диагностика: вход на Tank с долгим ожиданием: вход медленный или застрял совсем"
    Session = @{ Fixture = "new:tank"; Companion = $true; Env = @{ COOP_TEST_STALL_WAIT = "280" } }
    Params = @{}
    Body = {
        param($P)
        Step "it came in" {
            Check ((Count-Log companion 'never began to load') -eq 0) "no watchdog ended a try"
            Pause-Game 5
        }
    }
}
