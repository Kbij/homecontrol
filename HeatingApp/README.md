# Verwarming

Android-app (Kotlin + Jetpack Compose) die de kamers toont met hun temperatuur. Met − en + pas je de temperatuur aan per
halve graad, en per kamer kan je het schema aanpassen of uitzetten. De rest (grafiek, naam, relais, sensor) zit in
`HeatingAdmin`. Vereist Android 8 of hoger.

De app is enkel verbonden zolang ze open staat. Server en poort stel je in via het tandwiel (standaard `kiosk.lan`, `5679`).

## Bouwen en installeren

`deploy.ps1` bouwt de app, installeert ze op de telefoon en start ze. De instellingen blijven behouden.

```
.\deploy.ps1                       # telefoon via usb, met USB-foutopsporing aan
.\deploy.ps1 -Pair <ip>:<poort>    # eenmalig koppelen via wifi, vraagt de koppelingscode
.\deploy.ps1 -Ip <ip>:<poort>      # installeren via wifi
.\deploy.ps1 -BuildOnly            # enkel bouwen
```

Zet **Draadloze foutopsporing** aan in de ontwikkelaarsopties. De poort bij `-Pair` staat in het venster met de
koppelingscode, die bij `-Ip` op het hoofdscherm van Draadloze foutopsporing. Die laatste verandert meestal na een herstart.

`local.properties` moet het pad van de Android SDK bevatten: `sdk.dir=D\:\\Android\\Sdk`

Tests: `gradlew testDebugUnitTest`. De schermen draaien daarbij op de pc; afbeeldingen komen in `app/build/screenshots`.

## Wachtwoord en VPN

Van buitenshuis werkt de app via je VPN. Zet geen enkele poort van de server open naar het internet.

De app kan aanmelden met een wachtwoord, op dezelfde manier als bij rgb-clock: het wachtwoord gaat nooit over het netwerk en
elk bericht is ondertekend. De inhoud is niet versleuteld; dat doet de VPN. Vul het wachtwoord in via het tandwiel, samen met
poort 5680.

De server opent poort 5680 enkel met `--apppassword` (minstens 12 tekens) in `hcserver.conf`. Met een leeg wachtwoord gebruikt
de app het protocol van poort 5679, zonder aanmelden.
