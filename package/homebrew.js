// Tells the PS5's homebrew launcher (websrv) how to start DGG.
async function main() {
    return {
        mainText: "DGG",
        secondaryText: "Destiny's stream and live chat",
        onclick: async () => ({
            path: window.workingDir + "/eboot.elf",
            args: [window.workingDir],
            cwd: window.workingDir
        })
    };
}
