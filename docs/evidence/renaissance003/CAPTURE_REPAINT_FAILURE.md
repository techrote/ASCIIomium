# Rejected CEF repaint — retained failure receipt

Both sources below failed the Release CEF capture gate. Both passed 35/35 native Debug and 35/35 native Release tests and the Debug resize capture. Later real-runtime, visual-atlas and package gates were not reached. The corrected implementation requires a subsequent exact-source Windows run; these failed runs remain failed.

| Source / tree | Actual run / job |
| --- | --- |
| `4319490506908d92f0be5aa4869445bd1759101d` / `0f99468c4d8e50dcadeda1f981052c56ca605ae1` | [48191667305](https://github.com/techrote/ASCIIomium/actions/runs/48191667305) / `147920813188` |
| `1855460dbc452f74769c63f50060722377ba567e` / `a5c0a91a822fb5220233829c6bdde575dd82ac35` | [48192221315](https://github.com/techrote/ASCIIomium/actions/runs/48192221315) / `147922719369` |

## Observed failure and causal check

Release requested the local motion fixture at 640×360, a 30 FPS CEF cap, at least six paints and a 20,000 ms timeout. Both reports record completed HTTP 200 loading, no callback failure, clean closure and **requested_action=repaint, request_accepted=false**. For 4319490, baseline/final generation and paint count were zero. For 1855460, baseline/final generation and paint count were one. Neither received a newer post-load paint. The empty 4319490 view's RGB span is an unsigned sentinel subtraction on invalid pixels, not an image measurement.

The [failed capture source](https://github.com/techrote/ASCIIomium/blob/1855460dbc452f74769c63f50060722377ba567e/tools/cef_capture.cpp) called `Navigate(Repaint)` and required acceptance before entering its next paint wait. The [same source's Navigate switch](https://github.com/techrote/ASCIIomium/blob/1855460dbc452f74769c63f50060722377ba567e/src/browser/osr_client.cpp) had no Repaint case, so its default returned false. This directly explains both immediate rejections; no timing or callback-failure hypothesis is needed.

The correction admits Repaint only through the existing pre-create/closing/callback guards, obtains a live host and calls `Invalidate(PET_VIEW)`. Capture also waits for an initial view before recording the post-load baseline, then makes exactly one repaint or actual resize request. It still requires true acceptance, a strictly newer generation, valid pixels and the original size/minimum-paint/contrast conditions. The first-view barrier alone would not fix the rejected command. Native tests check lifecycle rejection; actual capture additionally checks rejection before creation and immediately after closing a live browser. No fabricated paint, reduced minimum or fake success is accepted.

## Verified custody

Downloaded ZIP bytes matched GitHub artifact metadata before extracting the unmodified reports. Both reports identify their exact clean source/tree and CEF `151.3.17+gf059e67+chromium-151.0.7922.138`, with matching runtime headers.

| Source | CEF artifact / ZIP bytes | ZIP SHA-256 |
| --- | --- | --- |
| 4319490 | [16232576224](https://github.com/techrote/ASCIIomium/actions/runs/48191667305/artifacts/16232576224) / 188618 | `c3be548a1e128d5498205ca1991c32aef7aa4357affebeac75134fb37f6c6d2a` |
| 1855460 | [16233366024](https://github.com/techrote/ASCIIomium/actions/runs/48192221315/artifacts/16233366024) / 188637 | `d7e63237c2f9241a2a7a609049d47660e533c443aaae681f4ff0866e3b489a83` |

| Retained evidence | Bytes | SHA-256 |
| --- | ---: | --- |
| [4319490 raw capture JSON](4319490-cef-motion-release-failure.json) | 1554 | `2afd8f579daef868ecb49a3a97db07e9c47c1875c46dc67e8b21e01651075d05` |
| [1855460 raw capture JSON](1855460-cef-motion-release-failure.json) | 1557 | `3e6e35933b64e5aa1b6a59b19425a430301434b3e056d386b809e4bb9bb51cc4` |
| [4319490 exact job-log excerpt](4319490-capture-job-excerpt.txt) | 1281 | `1149b23214c465d8fa84c322b2e525b391f302cfed17828b1b19e626c46bae4a` |
| [1855460 exact job-log excerpt](1855460-capture-job-excerpt.txt) | 1277 | `09354e3c2c31cae8de1572d37375daa3d25a73c655b222ed0c3f81a5049c6a41` |

The excerpts concatenate the original native-pass lines, Debug capture result and complete Release capture command/failure segment without changing those lines. Full decoded UTF-8 job logs remain accessible through the run/job links: 4319490 was 134939 bytes, SHA-256 `175313295af54d74ef8f49d6daff66a46925e88d7142b94d8c056fc6e744ae5f`; 1855460 was 135779 bytes, SHA-256 `cb6d59a99d12c7b91e1f9d215022f97f67ecb5d254d3a30fb3369d58d9f6a4c9`. These digests describe text returned by the GitHub decoded-job-log API, not a separate compressed raw-log archive. JSON and excerpt line endings are preserved. These are hosted failure records, not physical terminal observations.
