// ASUS T305CA (Kaby Lake HD 615) has no AV1 hardware decode.
// Disable AV1 so sites fall back to H.264/VP9, which the iGPU can decode via VA-API.
pref("media.av1.enabled", false);
