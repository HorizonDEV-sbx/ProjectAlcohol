import DGRCore
import SwiftUI

struct MainView: View {
    @ObservedObject var model: Model
    @State private var showCode = false
    @State private var confirmNew = false

    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            state
            if !model.synthetic, !model.canRecord || !model.canControl { permissions }
            pairing
            settings
            Text("Tieni il Mac acceso e questa finestra aperta. Se la chiudi, lo streaming si ferma.")
                .font(.callout).foregroundStyle(.secondary)
        }
        .padding(20)
        .frame(width: 440)
        .fixedSize(horizontal: false, vertical: true)
    }

    // MARK: State

    private var state: some View {
        HStack(alignment: .top, spacing: 14) {
            Image(systemName: look.icon).font(.system(size: 30)).foregroundStyle(look.color).frame(width: 40)
            VStack(alignment: .leading, spacing: 4) {
                Text(look.title).font(.title2.bold())
                Text(look.detail).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                if model.error != nil { Button("Riprova") { model.start() }.padding(.top, 4) }
            }
        }
        .accessibilityElement(children: .contain)
    }

    private var look: (icon: String, color: Color, title: String, detail: String) {
        if let e = model.error { return ("exclamationmark.triangle.fill", .orange, "Streaming fermo", e) }
        guard model.connected else {
            switch model.reach {
            case .searching: return ("dot.radiowaves.left.and.right", .pink, "Pronto in casa", "Sto rendendo il Mac raggiungibile anche da internet…")
            case .ready: return ("checkmark.circle.fill", .green, "Pronto", "Apri la bolla sulla Vita, in casa o fuori.")
            case .needsRouterPort:
                if model.routerOpen == true { return ("checkmark.circle.fill", .green, "Pronto", "Apri la bolla sulla Vita, in casa o fuori.") }
                return ("house.circle.fill", .orange, "Pronto in casa", "Fuori casa questa rete può bloccare la Vita: se succede, attiva la porta del router qui sotto.")
            case .offline: return ("wifi.slash", .orange, "Pronto in casa", "Il Mac non è collegato a internet: fuori casa la Vita non può trovarlo.")
            }
        }
        switch model.status {
        case .streaming: return ("gamecontroller.fill", .green, "Vita collegata", model.synthetic ? "Trasmetto immagini di prova." : "Il gioco è in streaming.")
        case .launching: return ("hourglass", .pink, "Avvio il gioco", "Steam può metterci fino a un minuto.")
        case .waitingForWindow: return ("hourglass", .pink, "Avvio il gioco", model.statusText + ".")
        case .launchDisabled: return ("play.circle.fill", .orange, "Vita collegata", "Apri il gioco sul Mac: lo streaming parte da solo.")
        case .missingPermission: return ("lock.fill", .orange, "Vita collegata", "Manca il permesso di registrare lo schermo.")
        case .failed: return ("exclamationmark.triangle.fill", .orange, "Vita collegata", model.statusText)
        case nil: return ("gamecontroller.fill", .green, "Vita collegata", "Cerco il gioco…")
        }
    }

    // MARK: Permissions

    private var permissions: some View {
        GroupBox("Permessi da attivare") {
            VStack(alignment: .leading, spacing: 12) {
                if !model.canRecord {
                    row("Registrazione schermo", "Serve per inviare l'immagine del gioco. Dopo averlo attivato, riapri l'app.") {
                        if model.askedRecording { Button("Riapri l'app") { model.reopen() } } else { Button("Attiva…") { model.askRecording() } }
                    }
                }
                if !model.canControl {
                    row("Accessibilità", "Serve perché i tasti della Vita arrivino al gioco. Se risulta già attivo, togli DGR Stream dall'elenco con − e premi di nuovo Attiva.") { Button("Attiva…") { model.askControl() } }
                }
            }.padding(8)
        }
    }
    private func row(_ title: String, _ detail: String, @ViewBuilder _ button: () -> some View) -> some View {
        HStack {
            VStack(alignment: .leading, spacing: 2) {
                Text(title)
                Text(detail).font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
            Spacer(minLength: 12)
            button()
        }
    }

    // MARK: Pairing

    private var visible: Bool { showCode || !model.paired }
    private var pairing: some View {
        GroupBox("Codice per la Vita") {
            VStack(alignment: .leading, spacing: 8) {
                if let c = model.code {
                    HStack {
                        Text(visible ? PairingCode.pretty(c) : "••••-••••-••••-••••")
                            .font(.system(size: 21, weight: .semibold, design: .monospaced))
                            .textSelection(.enabled)
                            .accessibilityLabel(visible ? PairingCode.pretty(c) : "Codice nascosto")
                        Spacer()
                        if model.paired { Button(showCode ? "Nascondi" : "Mostra") { showCode.toggle() } }
                    }
                    Text("Si scrive sulla Vita solo la prima volta. Non darlo a nessuno: chi lo ha può vedere e comandare il gioco.")
                        .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                } else {
                    Text("La chiave attuale non ha un codice: creane uno nuovo.").foregroundStyle(.secondary)
                }
                Button("Crea un nuovo codice…") { confirmNew = true }
            }
            .frame(maxWidth: .infinity, alignment: .leading).padding(8)
        }
        .confirmationDialog("Creare un nuovo codice?", isPresented: $confirmNew) {
            Button("Crea nuovo codice", role: .destructive) { showCode = false; model.newCode() }
            Button("Annulla", role: .cancel) {}
        } message: { Text("La Vita abbinata ora non potrà più collegarsi finché non scrivi il nuovo codice.") }
    }

    // MARK: Settings

    private var settings: some View {
        VStack(alignment: .leading, spacing: 12) {
            Toggle(isOn: Binding(get: { model.config.launchEnabled }, set: { v in model.change { $0.launchEnabled = v } })) {
                Text("Avvia il gioco quando apro la bolla")
                Text(model.config.launch.isEmpty ? "STranslator non trovato: apri il gioco a mano." : "Apre Steam con STranslator e poi il gioco.")
            }
            .disabled(model.connected || model.config.launch.isEmpty)
            Toggle(isOn: Binding(get: { model.config.keepUnlocked ?? false }, set: { v in model.change { $0.keepUnlocked = v } })) {
                Text("Non far bloccare il Mac mentre aspetto la Vita")
                Text("Serve per giocare fuori casa: a Mac bloccato il gioco non si vede. Lascia lo schermo acceso e il Mac utilizzabile da chi è lì.")
            }
            .disabled(model.connected)
            Toggle(isOn: Binding(get: { model.config.openRouterPort ?? false }, set: { v in model.change { $0.openRouterPort = v } })) {
                Text("Apri una porta sul router")
                Text(routerDetail)
            }
            .disabled(model.connected)
        }
        .fixedSize(horizontal: false, vertical: true)
    }
    private var routerDetail: String {
        switch (model.config.openRouterPort ?? false, model.routerOpen) {
        case (true, true): return "Porta UDP \(model.config.port) aperta. Si richiude quando chiudi l'app."
        case (true, false): return "Il router non ha accettato la richiesta."
        case (true, nil): return "Chiedo al router…"
        default: return "Solo se fuori casa non si collega: rende questa porta del Mac raggiungibile da internet."
        }
    }
}
