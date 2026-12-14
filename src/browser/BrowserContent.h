#pragma once
namespace scalar {
// Only hide Google's browser-install callout. Other frames, sign-in prompts,
// consent dialogs and normal Chrome search results remain untouched.
inline constexpr char browserContentFilter[]=R"JS((() => {
    const google = /(^|\.)google\.(?:com|[a-z]{2,3}|(?:com|co)\.[a-z]{2})$/i;
    if (!google.test(location.hostname)) return;
    const hidden = new WeakMap();
    const hidePromotion = frame => {
        if (frame.tagName !== 'IFRAME') return;
        let url;
        try { url = new URL(frame.getAttribute('src') || '', location.href); }
        catch (_) { url = null; }
        if (url && /^ogs\.google\.(?:com|[a-z]{2,3}|(?:com|co)\.[a-z]{2})$/i.test(url.hostname)
            && /^\/widget\/callout(?:\/|$)/.test(url.pathname)) {
            if (!hidden.has(frame)) hidden.set(frame, [frame.style.getPropertyValue('display'), frame.style.getPropertyPriority('display')]);
            if (frame.style.getPropertyValue('display') !== 'none' || frame.style.getPropertyPriority('display') !== 'important')
                frame.style.setProperty('display', 'none', 'important');
        } else if (hidden.has(frame)) {
            const [value, priority] = hidden.get(frame);
            if (value) frame.style.setProperty('display', value, priority);
            else frame.style.removeProperty('display');
            hidden.delete(frame);
        }
    };
    const scan = node => {
        if (node.nodeType !== 1) return;
        hidePromotion(node);
        for (const frame of node.querySelectorAll('iframe')) hidePromotion(frame);
    };
    new MutationObserver(records => {
        for (const record of records) {
            if (record.type === 'attributes') hidePromotion(record.target);
            else for (const node of record.addedNodes) scan(node);
        }
    }).observe(document, {childList: true, subtree: true, attributes: true, attributeFilter: ['src', 'style']});
    if (document.documentElement) scan(document.documentElement);
})();)JS";
}
