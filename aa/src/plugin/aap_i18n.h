#ifndef AAP_I18N_H
#define AAP_I18N_H
/* UI localisation from the CIC's own language setting.
 *
 * Source: RHMI data model mmi.language (raDataRequestModel 231 in AAPlugin.xml), the
 * same data-update mechanism as vehicle.location; no HmiMain addresses, so it works on
 * every profile (approach from PR #38 by 0lfu). See onLanguage() in AAPlugin.cpp.
 * Numbering: only the values where the IBA ELanguage switch (0x082bc844) and the NCS
 * coding list agree are mapped: 1 de, 2/3 en, 4 es, 5 it, 6 fr, 7 nl, 17 pt, plus the
 * values a car log confirmed: 8 nl (C13 E9x B1009-500-1019C set to Dutch reports 8) and
 * 18 pl (seen in a car). 15/16 differ between the two lists (fr-CA/ko, es-MX/ru) and
 * stay English until a car log shows the real meaning; the raw number is always logged
 * ("CIC language (mmi.language)").
 *
 * The English texts in the code are the keys, so internal str_eq() comparisons
 * keep working: only text sent to the HMI models is translated. This file is
 * UTF-8 without BOM (build.py checks it): ui() sends the texts as UTF-16, so
 * accents show. Table generated from a row list (en, es, de, fr, it, nl, pt, pl). */

enum AapLang { AAP_EN = 0, AAP_ES, AAP_DE, AAP_FR, AAP_IT, AAP_NL, AAP_PT, AAP_PL, AAP_LANGS };

/* .bss (no static ctors on the CIC): 0 = English until read. */
static volatile int g_lang;        /* AapLang */
static int g_lang_raw;             /* last mmi.language value (0 = none yet) */

static int aap_lang_from_cic(int e) {
    switch (e) {
    case 1: return AAP_DE;
    case 4: return AAP_ES;
    case 5: return AAP_IT;
    case 6: return AAP_FR;
    case 7: return AAP_NL;
    case 8: return AAP_NL;      /* car log: C13 E9x (B1009-500-1019C), CIC set to Dutch, mmi.language = 8 */
    case 17: return AAP_PT;
    case 18: return AAP_PL;     /* seen in a car (see above) */
    default: return AAP_EN;
    }
}

#ifdef AAP_TEXT_SIZE
/* Load once on the HMI language callback. Publish only complete, matching rows. */
static char aap_text_data[AAP_TEXT_SIZE];
static const char* kAapTexts[] = {
#define AAP_ROW(en, es, de, fr, it, nl, pt, pl) 0
#else
#define AAP_ROW(en, es, de, fr, it, nl, pt, pl) \
    en "\0" es "\0" de "\0" fr "\0" it "\0" nl "\0" pt "\0" pl
static const char* const kAapTexts[] = {
#endif
 AAP_ROW("Starting AA 10%", "Arrancando AA 10%", "AA startet 10%", "Démarrage AA 10%", "Avvio AA 10%", "AA starten 10%", "A iniciar AA 10%", "Uruchamianie AA 10%"),
 AAP_ROW("Waiting for phone 20%", "Esperando móvil 20%", "Warte auf Telefon 20%", "Attente du téléphone 20%", "Attesa telefono 20%", "Wachten op telefoon 20%", "A aguardar telemóvel 20%", "Czekam na telefon 20%"),
 AAP_ROW("Connecting phone 30%", "Conectando móvil 30%", "Verbinde Telefon 30%", "Connexion du téléphone 30%", "Connessione telefono 30%", "Telefoon verbinden 30%", "A ligar telemóvel 30%", "Łączenie telefonu 30%"),
 AAP_ROW("Preparing video 50%", "Preparando vídeo 50%", "Video vorbereiten 50%", "Préparation vidéo 50%", "Preparazione video 50%", "Video voorbereiden 50%", "A preparar vídeo 50%", "Przygotowanie wideo 50%"),
 AAP_ROW("Preparing music 70%", "Preparando música 70%", "Musik vorbereiten 70%", "Préparation musique 70%", "Preparazione musica 70%", "Muziek voorbereiden 70%", "A preparar música 70%", "Przygotowanie muzyki 70%"),
 AAP_ROW("Opening AA 90%", "Abriendo AA 90%", "AA öffnen 90%", "Ouverture AA 90%", "Apertura AA 90%", "AA openen 90%", "A abrir AA 90%", "Otwieranie AA 90%"),
 AAP_ROW("AA connected 100%", "AA conectado 100%", "AA verbunden 100%", "AA connecté 100%", "AA connesso 100%", "AA verbonden 100%", "AA ligado 100%", "AA połączone 100%"),
 AAP_ROW("Reconnecting phone", "Reconectando móvil", "Telefon erneut verbinden", "Reconnexion du téléphone", "Riconnessione telefono", "Telefoon opnieuw verbinden", "A voltar a ligar o telemóvel", "Ponowne łączenie telefonu"),
 AAP_ROW("AA disconnected", "AA desconectado", "AA getrennt", "AA déconnecté", "AA disconnesso", "AA niet verbonden", "AA desligado", "AA rozłączone"),
 AAP_ROW("Check the phone cable", "Revisa el cable del móvil", "Telefonkabel prüfen", "Vérifiez le câble du téléphone", "Controlla il cavo del telefono", "Controleer de telefoonkabel", "Verifique o cabo do telemóvel", "Sprawdź kabel telefonu"),
 AAP_ROW("Unable to start AA", "No se pudo iniciar AA", "AA konnte nicht starten", "Démarrage AA impossible", "Avvio AA non riuscito", "AA starten mislukt", "Não foi possível iniciar AA", "Nie można uruchomić AA"),
 AAP_ROW("Unable to show AA", "No se pudo mostrar AA", "AA kann nicht angezeigt werden", "Affichage AA impossible", "Impossibile mostrare AA", "AA weergeven mislukt", "Não foi possível mostrar AA", "Nie można wyświetlić AA"),
 AAP_ROW("Connect the phone via USB...", "Conecta el móvil por USB...", "Telefon per USB verbinden...", "Branchez le téléphone en USB...", "Collega il telefono via USB...", "Sluit de telefoon aan via USB...", "Ligue o telemóvel por USB...", "Podłącz telefon przez USB..."),
 AAP_ROW("Closing previous video, wait a few seconds", "Cerrando vídeo anterior, espera unos segundos", "Vorheriges Video wird beendet, bitte warten", "Fermeture de la vidéo précédente, patientez", "Chiusura video precedente, attendi qualche secondo", "Vorige video wordt gesloten, even geduld", "A fechar o vídeo anterior, aguarde", "Zamykanie poprzedniego wideo, poczekaj chwilę"),
 AAP_ROW("libcicaa.so missing (install)", "Falta libcicaa.so (instalar)", "libcicaa.so fehlt (installieren)", "libcicaa.so manquant (installer)", "Manca libcicaa.so (installare)", "libcicaa.so ontbreekt (installeren)", "Falta libcicaa.so (instalar)", "Brak libcicaa.so (zainstaluj)"),
 AAP_ROW("Could not load libcicaa.so", "No se pudo cargar libcicaa.so", "libcicaa.so konnte nicht geladen werden", "Impossible de charger libcicaa.so", "Impossibile caricare libcicaa.so", "Kan libcicaa.so niet laden", "Não foi possível carregar libcicaa.so", "Nie można załadować libcicaa.so"),
 AAP_ROW("libcicaa.so incompatible", "libcicaa.so incompatible", "libcicaa.so inkompatibel", "libcicaa.so incompatible", "libcicaa.so incompatibile", "libcicaa.so niet compatibel", "libcicaa.so incompatível", "libcicaa.so niezgodna"),
 AAP_ROW("Already running", "Ya en marcha", "Läuft bereits", "Déjà en cours", "Già in esecuzione", "Draait al", "Já em execução", "Już działa"),
 AAP_ROW("Error starting AA", "Error arrancando AA", "Fehler beim Starten von AA", "Erreur au démarrage d'AA", "Errore avvio AA", "Fout bij starten AA", "Erro ao iniciar AA", "Błąd uruchamiania AA"),
 AAP_ROW("Error creating thread", "Error creando hilo", "Fehler beim Erstellen des Threads", "Erreur de creation du thread", "Errore creazione thread", "Fout bij maken thread", "Erro ao criar thread", "Błąd tworzenia wątku"),
 AAP_ROW("Could not load the patched DSP (reinstall)", "No se pudo cargar el DSP parcheado (reinstalar)", "Gepatchter DSP nicht ladbar (neu installieren)", "Impossible de charger le DSP modifié (réinstaller)", "Impossibile caricare il DSP modificato (reinstallare)", "Gepatchte DSP niet geladen (opnieuw installeren)", "Não foi possível carregar o DSP (reinstalar)", "Nie można załadować zmodyfikowanego DSP (zainstaluj ponownie)"),
 AAP_ROW("Wrong HMI thread", "Hilo HMI distinto", "Falscher HMI-Thread", "Mauvais thread HMI", "Thread HMI errato", "Verkeerde HMI-thread", "Thread HMI errado", "Niewłaściwy wątek HMI"),
 AAP_ROW("Different HmiMain: not compatible", "HmiMain distinto: no compatible", "Anderes HmiMain: nicht kompatibel", "HmiMain different : incompatible", "HmiMain diverso: non compatibile", "Andere HmiMain: niet compatibel", "HmiMain diferente: incompatível", "Inny HmiMain: niezgodny"),
 AAP_ROW("CIC video services missing", "Faltan servicios de vídeo del CIC", "CIC-Videodienste fehlen", "Services vidéo du CIC absents", "Servizi video del CIC mancanti", "CIC-videodiensten ontbreken", "Faltam serviços de vídeo do CIC", "Brak usług wideo CIC"),
 AAP_ROW("Unexpected service layout", "Layout de servicios distinto", "Unerwartete Dienststruktur", "Structure des services inattendue", "Struttura servizi inattesa", "Onverwachte dienstindeling", "Estrutura de serviços inesperada", "Nieoczekiwany układ usług"),
 AAP_ROW("Could not register listener", "No se pudo registrar listener", "Listener konnte nicht registriert werden", "Impossible d'enregistrer l'écouteur", "Impossibile registrare il listener", "Kan listener niet registreren", "Não foi possível registar o listener", "Nie można zarejestrować listenera"),
 AAP_ROW("Property subscription failed", "Suscripción de propiedades falló", "Eigenschaftsabo fehlgeschlagen", "Échec de l'abonnement aux propriétés", "Sottoscrizione proprietà fallita", "Abonnement op eigenschappen mislukt", "Subscrição de propriedades falhou", "Subskrypcja właściwości nieudana"),
 AAP_ROW("Video screen busy with another source", "Pantalla de vídeo ocupada por otra fuente", "Videobild von anderer Quelle belegt", "Écran vidéo occupé par une autre source", "Schermo video occupato da un'altra sorgente", "Videoscherm bezet door andere bron", "Ecrã de vídeo ocupado por outra fonte", "Ekran wideo zajęty przez inne źródło"),
 AAP_ROW("Unexpected video table", "Tabla de vídeo distinta", "Unerwartete Videotabelle", "Table vidéo inattendue", "Tabella video inattesa", "Onverwachte videotabel", "Tabela de vídeo inesperada", "Nieoczekiwana tabela wideo"),
 AAP_ROW("Waiting for video route", "Esperando ruta de vídeo", "Warte auf Videopfad", "Attente du chemin vidéo", "In attesa del percorso video", "Wachten op videoroute", "A aguardar rota de vídeo", "Czekam na trasę wideo"),
 AAP_ROW("Video route changed by another client", "Ruta de vídeo cambiada por otro cliente", "Videopfad von anderem Client geändert", "Chemin vidéo modifié par un autre client", "Percorso video cambiato da un altro client", "Videoroute gewijzigd door andere client", "Rota de vídeo alterada por outro cliente", "Trasa wideo zmieniona przez innego klienta"),
 AAP_ROW("Video restore failed; restart the CIC", "Fallo restaurando vídeo; reinicia el CIC", "Video-Wiederherstellung fehlgeschlagen; CIC neu starten", "Échec de restauration vidéo ; redémarrez le CIC", "Ripristino video fallito; riavvia il CIC", "Video herstellen mislukt; herstart de CIC", "Falha ao restaurar vídeo; reinicie o CIC", "Przywracanie wideo nieudane; uruchom ponownie CIC"),
 AAP_ROW("Could not start cicaalive", "No se pudo arrancar cicaalive", "cicaalive konnte nicht gestartet werden", "Impossible de démarrer cicaalive", "Impossibile avviare cicaalive", "Kan cicaalive niet starten", "Não foi possível iniciar cicaalive", "Nie można uruchomić cicaalive"),
 AAP_ROW("cicaalive ended before showing video", "cicaalive terminó antes de mostrar vídeo", "cicaalive vor Videoanzeige beendet", "cicaalive s'est arrêté avant la vidéo", "cicaalive terminato prima del video", "cicaalive gestopt voor video zichtbaar was", "cicaalive terminou antes do vídeo", "cicaalive zakończył się przed pokazaniem wideo"),
 AAP_ROW("Action outside the HMI thread", "Acción fuera del hilo HMI", "Aktion außerhalb des HMI-Threads", "Action hors du thread HMI", "Azione fuori dal thread HMI", "Actie buiten HMI-thread", "Ação fora do thread HMI", "Akcja poza wątkiem HMI"),
 AAP_ROW("Callback outside the HMI thread", "Callback fuera del hilo HMI", "Callback außerhalb des HMI-Threads", "Callback hors du thread HMI", "Callback fuori dal thread HMI", "Callback buiten HMI-thread", "Callback fora do thread HMI", "Callback poza wątkiem HMI"),
 AAP_ROW("cicaalive missing (reinstall)", "Falta cicaalive (reinstalar)", "cicaalive fehlt (neu installieren)", "cicaalive manquant (réinstaller)", "Manca cicaalive (reinstallare)", "cicaalive ontbreekt (opnieuw installeren)", "Falta cicaalive (reinstalar)", "Brak cicaalive (zainstaluj ponownie)"),
 AAP_ROW("Video layer busy with another client", "Capa de vídeo ocupada por otro cliente", "Videoebene von anderem Client belegt", "Couche vidéo occupée par un autre client", "Livello video occupato da un altro client", "Videolaag bezet door andere client", "Camada de vídeo ocupada por outro cliente", "Warstwa wideo zajęta przez innego klienta"),
 AAP_ROW("HMI thread not verified", "Hilo HMI no verificado", "HMI-Thread nicht verifiziert", "Thread HMI non vérifié", "Thread HMI non verificato", "HMI-thread niet geverifieerd", "Thread HMI não verificado", "Wątek HMI niezweryfikowany"),
 AAP_ROW("CIC thread not verified.", "Hilo del CIC no verificado.", "CIC-Thread nicht verifiziert.", "Thread du CIC non vérifié.", "Thread del CIC non verificato.", "CIC-thread niet geverifieerd.", "Thread do CIC não verificado.", "Wątek CIC niezweryfikowany."),
 AAP_ROW("cicaalive not installed.", "Falta cicaalive instalado.", "cicaalive ist nicht installiert.", "cicaalive n'est pas installé.", "cicaalive non installato.", "cicaalive is niet geïnstalleerd.", "cicaalive não está instalado.", "cicaalive nie jest zainstalowany."),
 AAP_ROW("CIC not responding; restart the CIC.", "El CIC no responde; reinicia el CIC.", "CIC reagiert nicht; CIC neu starten.", "Le CIC ne répond pas ; redémarrez-le.", "Il CIC non risponde; riavvia il CIC.", "De CIC reageert niet; herstart de CIC.", "O CIC não responde; reinicie o CIC.", "CIC nie odpowiada; uruchom ponownie CIC."),
 AAP_ROW("CIC not responding.", "El CIC no responde.", "CIC reagiert nicht.", "Le CIC ne répond pas.", "Il CIC non risponde.", "De CIC reageert niet.", "O CIC não responde.", "CIC nie odpowiada."),
 AAP_ROW("Cannot communicate with the CIC.", "No se puede comunicar con el CIC.", "Keine Kommunikation mit dem CIC.", "Communication impossible avec le CIC.", "Impossibile comunicare con il CIC.", "Kan niet communiceren met de CIC.", "Não é possível comunicar com o CIC.", "Brak komunikacji z CIC."),
 AAP_ROW("Could not complete the operation.", "No se pudo completar la operación.", "Vorgang konnte nicht abgeschlossen werden.", "L'opération n'a pas pu aboutir.", "Impossibile completare l'operazione.", "De bewerking kon niet worden voltooid.", "Não foi possível concluir a operação.", "Nie można ukończyć operacji."),
 AAP_ROW("Unknown player.", "Reproductor desconocido.", "Unbekannter Player.", "Lecteur inconnu.", "Lettore sconosciuto.", "Onbekende speler.", "Leitor desconhecido.", "Nieznany odtwarzacz."),
 AAP_ROW("A session is active or a close is pending. Press Stop.", "Hay una sesión activa o un cierre pendiente. Pulsa Detener.", "Sitzung aktiv oder wird beendet. Stopp drücken.", "Session active ou fermeture en cours. Appuyez sur Arrêter.", "Sessione attiva o in chiusura. Premi Stop.", "Sessie actief of wordt gesloten. Druk op Stop.", "Sessão ativa ou a fechar. Prima Parar.", "Sesja aktywna lub trwa zamykanie. Naciśnij Stop."),
 AAP_ROW("Cannot prepare another session: close pending.", "No se puede preparar otra sesión: cierre pendiente.", "Keine neue Sitzung: Beenden ausstehend.", "Nouvelle session impossible : fermeture en attente.", "Impossibile preparare un'altra sessione: chiusura in corso.", "Geen nieuwe sessie mogelijk: sluiten bezig.", "Não é possível preparar outra sessão: fecho pendente.", "Nie można przygotować nowej sesji: trwa zamykanie."),
 AAP_ROW("Preparing player...", "Preparando reproductor...", "Player wird vorbereitet...", "Préparation du lecteur...", "Preparazione lettore...", "Speler voorbereiden...", "A preparar o leitor...", "Przygotowanie odtwarzacza..."),
 AAP_ROW("Stopping and releasing resources...", "Deteniendo y liberando recursos...", "Stoppe und gebe Ressourcen frei...", "Arret et libération des ressources...", "Arresto e rilascio risorse...", "Stoppen en bronnen vrijgeven...", "A parar e a libertar recursos...", "Zatrzymywanie i zwalnianie zasobów..."),
 AAP_ROW("Error; resources released.", "Error; recursos liberados.", "Fehler; Ressourcen freigegeben.", "Erreur ; ressources libérées.", "Errore; risorse rilasciate.", "Fout; bronnen vrijgegeven.", "Erro; recursos libertados.", "Błąd; zasoby zwolnione."),
 AAP_ROW("Stopped.", "Detenido.", "Gestoppt.", "Arrêté.", "Fermato.", "Gestopt.", "Parado.", "Zatrzymano."),
 AAP_ROW("Close not confirmed. Resources held; Stop retries.", "Cierre sin confirmar. Recursos retenidos; Detener lo reintenta.", "Beenden unbestätigt. Ressourcen gehalten; Stopp wiederholt.", "Fermeture non confirmée. Ressources retenues ; Arrêter réessaie.", "Chiusura non confermata. Risorse trattenute; Stop riprova.", "Sluiten niet bevestigd. Bronnen vastgehouden; Stop probeert opnieuw.", "Fecho não confirmado. Recursos retidos; Parar tenta de novo.", "Zamknięcie niepotwierdzone. Zasoby zatrzymane; Stop ponawia."),
 AAP_ROW("The CIC refused the close. Resources held; check the logs.", "El CIC rechazó el cierre. Recursos retenidos; revisa los logs.", "CIC hat Beenden abgelehnt. Ressourcen gehalten; Logs prüfen.", "Le CIC a refusé la fermeture. Ressources retenues ; voir les logs.", "Il CIC ha rifiutato la chiusura. Risorse trattenute; vedi i log.", "De CIC weigerde het sluiten. Bronnen vastgehouden; controleer de logs.", "O CIC recusou o fecho. Recursos retidos; ver os logs.", "CIC odmówił zamknięcia. Zasoby zatrzymane; sprawdź logi."),
 AAP_ROW("Timeout waiting for CIC confirmation.", "Tiempo agotado esperando confirmación del CIC.", "Zeitüberschreitung beim Warten auf CIC.", "Délai dépassé en attendant le CIC.", "Tempo scaduto in attesa del CIC.", "Time-out bij wachten op CIC.", "Tempo esgotado a aguardar o CIC.", "Przekroczono czas oczekiwania na potwierdzenie CIC."),
 AAP_ROW("The player ended with an error; check the logs.", "El reproductor terminó con error; revisa los logs.", "Player mit Fehler beendet; Logs prüfen.", "Le lecteur s'est arrêté sur une erreur ; voir les logs.", "Il lettore è terminato con errore; vedi i log.", "De speler stopte met een fout; zie de logs.", "O leitor terminou com erro; ver os logs.", "Odtwarzacz zakończył się błędem; sprawdź logi."),
 AAP_ROW("Timeout preparing the video; closing the session.", "Tiempo agotado preparando el vídeo; cerrando sesión.", "Zeitüberschreitung bei Videostart; Sitzung wird beendet.", "Délai dépassé pour la vidéo ; fermeture de la session.", "Tempo scaduto preparando il video; chiusura sessione.", "Time-out bij voorbereiden video; sessie wordt gesloten.", "Tempo esgotado a preparar o vídeo; a fechar sessão.", "Przekroczono czas przygotowania wideo; zamykanie sesji."),
 AAP_ROW("Player started.", "Reproductor iniciado.", "Player gestartet.", "Lecteur démarré.", "Lettore avviato.", "Speler gestart.", "Leitor iniciado.", "Odtwarzacz uruchomiony."),
 AAP_ROW("Connecting audio...", "Conectando audio...", "Audio wird verbunden...", "Connexion audio...", "Connessione audio...", "Audio verbinden...", "A ligar o audio...", "Łączenie audio..."),
 AAP_ROW("Opening video...", "Abriendo vídeo...", "Video wird geöffnet...", "Ouverture de la vidéo...", "Apertura video...", "Video openen...", "A abrir o vídeo...", "Otwieranie wideo..."),
 AAP_ROW("Connecting display...", "Conectando pantalla...", "Anzeige wird verbunden...", "Connexion de l'écran...", "Connessione schermo...", "Scherm verbinden...", "A ligar o ecrã...", "Łączenie wyświetlacza..."),
 AAP_ROW("Starting video...", "Arrancando vídeo...", "Video wird gestartet...", "Demarrage de la vidéo...", "Avvio video...", "Video starten...", "A iniciar o vídeo...", "Uruchamianie wideo..."),
 AAP_ROW("Preparing picture...", "Preparando imagen...", "Bild wird vorbereitet...", "Préparation de l'image...", "Preparazione immagine...", "Beeld voorbereiden...", "A preparar a imagem...", "Przygotowanie obrazu..."),
 AAP_ROW("Waiting for the CIC...", "Esperando al CIC...", "Warte auf CIC...", "Attente du CIC...", "In attesa del CIC...", "Wachten op CIC...", "A aguardar o CIC...", "Czekam na CIC..."),
 AAP_ROW("Connect", "Conectar", "Verbinden", "Connecter", "Connetti", "Verbinden", "Ligar", "Połącz"),
 AAP_ROW("Disconnect", "Desconectar", "Trennen", "Déconnecter", "Disconnetti", "Verbreken", "Desligar", "Rozłącz"),
 AAP_ROW("Switch Audio", "Cambiar audio", "Audio wechseln", "Changer audio", "Cambia audio", "Audio wisselen", "Mudar audio", "Zmień audio"),
 AAP_ROW("Logging", "Registro", "Protokoll", "Journal", "Registro", "Logboek", "Registo", "Logowanie"),
 AAP_ROW("Autoconnect", "Autoconexión", "Autoverbindung", "Connexion auto", "Connessione auto", "Autoverbinden", "Ligação auto", "Autopołączenie"),
 AAP_ROW("AA Audio", "Audio AA", "AA-Audio", "Audio AA", "Audio AA", "AA-audio", "Audio AA", "Audio AA"),
 AAP_ROW("BT Audio", "Audio BT", "BT-Audio", "Audio BT", "Audio BT", "BT-audio", "Audio BT", "Audio BT"),
 AAP_ROW(" | Auto", " | Auto", " | Auto", " | Auto", " | Auto", " | Auto", " | Auto", " | Auto"),
 AAP_ROW(" | Logs ON", " | Logs ON", " | Logs AN", " | Logs ON", " | Log ON", " | Logs AAN", " | Logs ON", " | Logi WŁ."),
 AAP_ROW("not started", "sin iniciar", "nicht gestartet", "non démarré", "non avviato", "niet gestart", "não iniciado", "nie uruchomiono"),
 AAP_ROW("starting...", "arrancando...", "startet...", "démarrage...", "avvio...", "starten...", "a iniciar...", "uruchamianie..."),
 AAP_ROW("error creating thread", "error creando hilo", "Fehler beim Erstellen des Threads", "erreur de creation du thread", "errore creazione thread", "fout bij maken thread", "erro ao criar thread", "błąd tworzenia wątku"),
 AAP_ROW("AA certificate missing", "Falta certificado AA", "AA-Zertifikat fehlt", "Certificat AA manquant", "Certificato AA mancante", "AA-certificaat ontbreekt", "Falta certificado AA", "Brak certyfikatu AA"),
 AAP_ROW("hu.crt/hu.key missing (put AAHU.CRT/AAHU.KEY on the USB stick and reinstall)", "falta hu.crt/hu.key (pon AAHU.CRT/AAHU.KEY en el USB y reinstala)", "hu.crt/hu.key fehlt (AAHU.CRT/AAHU.KEY auf USB legen, neu installieren)", "hu.crt/hu.key manquant (AAHU.CRT/AAHU.KEY sur la cle USB, réinstaller)", "manca hu.crt/hu.key (AAHU.CRT/AAHU.KEY sulla chiavetta, reinstallare)", "hu.crt/hu.key ontbreekt (AAHU.CRT/AAHU.KEY op USB, opnieuw installeren)", "falta hu.crt/hu.key (AAHU.CRT/AAHU.KEY na pen, reinstalar)", "Brak hu.crt/hu.key (umieść AAHU.CRT/AAHU.KEY na pendrive USB i zainstaluj ponownie)"),
 AAP_ROW("Waiting for phone on USB...", "Esperando móvil por USB...", "Warte auf Telefon an USB...", "Attente du téléphone en USB...", "In attesa del telefono via USB...", "Wachten op telefoon via USB...", "A aguardar telemóvel por USB...", "Czekam na telefon przez USB..."),
 AAP_ROW("No phone", "Sin móvil", "Kein Telefon", "Pas de téléphone", "Nessun telefono", "Geen telefoon", "Sem telemóvel", "Brak telefonu"),
 AAP_ROW("no Android Auto phone detected", "no se detectó móvil Android Auto", "kein Android-Auto-Telefon erkannt", "aucun téléphone Android Auto détecté", "nessun telefono Android Auto rilevato", "geen Android Auto-telefoon gevonden", "nenhum telemóvel Android Auto detetado", "nie wykryto telefonu z Android Auto"),
 AAP_ROW("Session ended", "Sesión terminada", "Sitzung beendet", "Session terminée", "Sessione terminata", "Sessie beëindigd", "Sessão terminada", "Sesja zakończona"),
 AAP_ROW("Session ended with error", "Sesión terminada con error", "Sitzung mit Fehler beendet", "Session terminée avec erreur", "Sessione terminata con errore", "Sessie beëindigd met fout", "Sessão terminada com erro", "Sesja zakończona błędem"),
 AAP_ROW("AA: session active", "AA: sesión activa", "AA: Sitzung aktiv", "AA : session active", "AA: sessione attiva", "AA: sessie actief", "AA: sessão ativa", "AA: sesja aktywna"),
 AAP_ROW("AA: AOA accessory detected", "AA: accesorio AOA detectado", "AA: AOA-Zubehoer erkannt", "AA : accessoire AOA détecté", "AA: accessorio AOA rilevato", "AA: AOA-accessoire gevonden", "AA: acessório AOA detetado", "AA: wykryto akcesorium AOA"),
 AAP_ROW("AA: phone detected, switching to AOA", "AA: móvil detectado, cambiando a AOA", "AA: Telefon erkannt, wechsle zu AOA", "AA : téléphone détecté, passage en AOA", "AA: telefono rilevato, passaggio ad AOA", "AA: telefoon gevonden, overschakelen naar AOA", "AA: telemóvel detetado, a mudar para AOA", "AA: wykryto telefon, przełączanie na AOA"),
};

#undef AAP_ROW

#ifdef AAP_TEXT_SIZE
static bool aap_load_texts() {
    if (kAapTexts[0]) return true;
    int fd = open(AAP_DIR "/texts.bin", 0);
    if (fd < 0) return false;
    unsigned used = 0;
    while (used < sizeof aap_text_data) {
        int n = read(fd, aap_text_data + used, sizeof aap_text_data - used);
        if (n <= 0) break;
        used += n;
    }
    char extra;
    bool complete = used == sizeof aap_text_data && read(fd, &extra, 1) == 0;
    close(fd);
    if (!complete) return false;
    unsigned hash = 2166136261U, count = 0;
    const unsigned rows = sizeof kAapTexts / sizeof kAapTexts[0];
    for (unsigned i = 0; i < used; ++i) {
        hash = (hash ^ (unsigned char)aap_text_data[i]) * 16777619U;
        if (!aap_text_data[i]) ++count;
    }
    if (hash != AAP_TEXT_HASH || count != rows * AAP_LANGS || aap_text_data[used-1]) return false;
    unsigned row = 1;
    for (unsigned i = 0, field = 0; i + 1 < used; ++i)
        if (!aap_text_data[i] && ++field % AAP_LANGS == 0)
            kAapTexts[row++] = aap_text_data + i + 1;
    kAapTexts[0] = aap_text_data;
    return true;
}
#endif

static int aap_streq(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/* English key -> current language. Unknown text is returned unchanged. */
static const char* tr(const char* en) {
    int l = g_lang;
    if (!en || l <= AAP_EN || l >= AAP_LANGS) return en;
#ifdef AAP_TEXT_SIZE
    if (!kAapTexts[0]) return en;
#endif
    for (unsigned i = 0; i < sizeof kAapTexts / sizeof kAapTexts[0]; ++i) {
        const char* text = kAapTexts[i];
        if (!aap_streq(text, en)) continue;
        for (int j = 0; j < l; ++j)
            while (*text++) {}
        return text;
    }
    return en;
}

#endif
