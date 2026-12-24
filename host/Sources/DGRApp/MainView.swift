import CDGR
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
            Text(tr(model.quickIcon ? DGR_T_KEEP_ON : DGR_T_KEEP_WINDOW))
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
                if model.error != nil { Button(tr(DGR_T_RETRY)) { model.start() }.padding(.top, 4) }
            }
        }
        .accessibilityElement(children: .contain)
    }

    private var look: (icon: String, color: Color, title: String, detail: String) {
        if let e = model.error { return ("exclamationmark.triangle.fill", .orange, tr(DGR_T_S_STOPPED), e) }
        guard model.connected else {
            switch model.reach {
            case .searching: return ("dot.radiowaves.left.and.right", .pink, tr(DGR_T_S_HOME), tr(DGR_T_S_HOME_WAIT))
            case .ready: return ("checkmark.circle.fill", .green, tr(DGR_T_S_READY), tr(DGR_T_S_READY_MORE))
            case .needsRouterPort:
                if model.routerOpen == true { return ("checkmark.circle.fill", .green, tr(DGR_T_S_READY), tr(DGR_T_S_READY_MORE)) }
                return ("house.circle.fill", .orange, tr(DGR_T_S_HOME), tr(DGR_T_S_PORT))
            case .offline: return ("wifi.slash", .orange, tr(DGR_T_S_HOME), tr(DGR_T_S_OFFLINE))
            }
        }
        switch model.status {
        case .streaming: return ("gamecontroller.fill", .green, tr(DGR_T_S_CONNECTED), model.synthetic ? tr(DGR_T_S_TEST) : tr(DGR_T_S_STREAMING))
        case .launching: return ("hourglass", .pink, tr(DGR_T_S_STARTING), tr(DGR_T_S_STEAM))
        case .waitingForWindow: return ("hourglass", .pink, tr(DGR_T_S_STARTING), model.statusText.isEmpty ? tr(DGR_T_S_STEAM) : model.statusText)
        case .launchDisabled: return ("play.circle.fill", .orange, tr(DGR_T_S_CONNECTED), tr(DGR_T_S_BY_HAND))
        case .missingPermission: return ("lock.fill", .orange, tr(DGR_T_S_CONNECTED), tr(DGR_T_NO_RECORDING))
        case .failed: return ("exclamationmark.triangle.fill", .orange, tr(DGR_T_S_CONNECTED), model.statusText)
        case nil: return ("gamecontroller.fill", .green, tr(DGR_T_S_CONNECTED), tr(DGR_T_S_LOOKING))
        }
    }

    // MARK: Permissions

    private var permissions: some View {
        GroupBox(tr(DGR_T_PERMISSIONS)) {
            VStack(alignment: .leading, spacing: 12) {
                if !model.canRecord {
                    row(tr(DGR_T_P_SCREEN), tr(DGR_T_P_SCREEN_HELP)) {
                        if model.askedRecording { Button(tr(DGR_T_P_REOPEN)) { model.reopen() } } else { Button(tr(DGR_T_P_ON)) { model.askRecording() } }
                    }
                }
                if !model.canControl {
                    row(tr(DGR_T_P_CONTROL), tr(DGR_T_P_CONTROL_HELP)) { Button(tr(DGR_T_P_ON)) { model.askControl() } }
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
        GroupBox(tr(DGR_T_CODE_TITLE)) {
            VStack(alignment: .leading, spacing: 8) {
                if let c = model.code {
                    HStack {
                        Text(visible ? PairingCode.pretty(c) : "••••-••••-••••-••••")
                            .font(.system(size: 21, weight: .semibold, design: .monospaced))
                            .textSelection(.enabled)
                            .accessibilityLabel(visible ? PairingCode.pretty(c) : tr(DGR_T_CODE_HIDDEN))
                        Spacer()
                        if model.paired { Button(showCode ? tr(DGR_T_HIDE) : tr(DGR_T_SHOW)) { showCode.toggle() } }
                    }
                    Text(tr(DGR_T_CODE_HELP))
                        .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                } else {
                    Text(tr(DGR_T_CODE_ABSENT)).foregroundStyle(.secondary)
                }
                Button(tr(DGR_T_CODE_NEW)) { confirmNew = true }
            }
            .frame(maxWidth: .infinity, alignment: .leading).padding(8)
        }
        .confirmationDialog(tr(DGR_T_CODE_NEW_ASK), isPresented: $confirmNew) {
            Button(tr(DGR_T_CODE_NEW_DO), role: .destructive) { showCode = false; model.newCode() }
            Button(tr(DGR_T_CANCEL), role: .cancel) {}
        } message: { Text(tr(DGR_T_CODE_NEW_WARN)) }
    }

    // MARK: Settings

    private var settings: some View {
        VStack(alignment: .leading, spacing: 12) {
            Toggle(isOn: Binding(get: { model.config.launchEnabled }, set: { v in model.change { $0.launchEnabled = v } })) {
                Text(tr(DGR_T_AUTO))
                Text(model.config.launch.isEmpty ? tr(DGR_T_AUTO_MAC_NO) : tr(DGR_T_AUTO_MAC))
            }
            .disabled(model.connected || model.config.launch.isEmpty)
            Toggle(isOn: Binding(get: { model.config.keepUnlocked ?? false }, set: { v in model.change { $0.keepUnlocked = v } })) {
                Text(tr(DGR_T_AWAKE))
                Text(tr(DGR_T_AWAKE_HELP))
            }
            .disabled(model.connected)
            Toggle(isOn: Binding(get: { model.config.openRouterPort ?? false }, set: { v in model.change { $0.openRouterPort = v } })) {
                Text(tr(DGR_T_ROUTER))
                Text(routerDetail)
            }
            .disabled(model.connected)
            Toggle(isOn: Binding(get: { model.quickIcon }, set: { v in model.changeLook { $0.quickIcon = v } })) {
                Text(tr(DGR_T_ICON_MAC))
                Text(tr(DGR_T_ICON_HELP))
            }
            Picker(tr(DGR_T_LANGUAGE), selection: Binding(get: { model.config.language ?? "en" }, set: { v in model.changeLook { $0.language = v } })) {
                ForEach(Language.all, id: \.code) { Text($0.name).tag($0.code) }
            }.frame(maxWidth: 260)
        }
        .fixedSize(horizontal: false, vertical: true)
    }
    private var routerDetail: String {
        switch (model.config.openRouterPort ?? false, model.routerOpen) {
        case (true, true): return tr(DGR_T_ROUTER_OPEN)
        case (true, false): return tr(DGR_T_ROUTER_NO)
        case (true, nil): return tr(DGR_T_ROUTER_ASK)
        default: return tr(DGR_T_ROUTER_HELP)
        }
    }
}
