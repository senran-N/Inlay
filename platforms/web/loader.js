(async () => {
    const status = document.querySelector("#status");
    try {
        if (!navigator.gpu || typeof WebAssembly.Suspending !== "function")
            throw Error("This app needs WebGPU and WebAssembly JSPI on HTTPS or localhost.");
        const [bundle, runtime] = await Promise.all([
            fetch("./app.inlaybundle").then(response => {
                if (!response.ok) throw Error("Could not load app.inlaybundle (" + response.status + ").");
                return response.arrayBuffer();
            }),
            InlayWeb({canvas: document.querySelector("canvas"), noInitialRun: true,
                onAbort(reason) { status.hidden = false; status.textContent = String(reason); }})
        ]);
        runtime.FS.writeFile("/app.inlaybundle", new Uint8Array(bundle));
        const result = await runtime.callMain([]);
        if (result) throw Error("The app exited with code " + result + ".");
    } catch (error) {
        status.hidden = false;
        status.textContent = String(error);
        console.error(error);
    }
})();
