import * as shell from "mshell";
import i18next from "../i18n";

const notificationsEnabled = () => {
    try {
        return !!JSON.parse(shell.diagnostics.effective_config()).debug_console;
    } catch {
        return false;
    }
};

export { installConsole } from "./console";

export const startProblemNotifier = (openProblems: () => void) => {
    const tick = () => {
        const fresh = shell.diagnostics.take_new_problems()
            .filter(p => p.severity === "error" || p.severity === "critical");
        if (fresh.length === 0 || !notificationsEnabled()) return;
        const t = i18next.t.bind(i18next);
        const first = fresh[0];
        const more = fresh.length > 1 ? ` (${t("problems.toastMore", { n: fresh.length - 1 })})` : "";
        shell.notification.send_with_buttons(
            t("problems.toastTitle"),
            `${first.title}${more}`,
            [[t("problems.toastView"), openProblems]]
        );
    };
    setTimeout(tick, 1500);
    setInterval(tick, 3000);
};
