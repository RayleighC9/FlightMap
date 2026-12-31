(() => {
    // 在引号内填写完整链接（含 https://）和邮箱，留空时显示「暂未开放」。
    const videoUrl = 'https://www.bilibili.com/video/BV1tY2szSErY/?share_source=copy_web&vd_source=f30dde1b4f89d1356235e81b9074792d';     // 插件介绍视频
    const channelUrl = 'https://m.bilibili.com/space/474307470';   // 个人视频主页
    const contactEmail = 'r_mattew@sjtu.edu.cn'; // 联系邮箱

    const dialog = document.getElementById('aboutDialog');
    const status = document.getElementById('aboutStatus');
    function webLink(value) {
        try {
            const parsed = new URL(value.trim());
            if (['https:', 'http:'].includes(parsed.protocol)) return parsed.href;
        } catch { /* Leave unconfigured links inactive. */ }
        return '';
    }
    const values = {
        aboutVideo: webLink(videoUrl),
        aboutChannel: webLink(channelUrl),
        aboutEmail: contactEmail.trim()
    };
    for (const button of dialog.querySelectorAll('[data-copy]')) {
        const id = button.dataset.copy;
        const value = values[id];
        const link = document.getElementById(id);
        if (!value) {
            link.dataset.i18n = 'aboutPending';
            link.textContent = t('aboutPending');
            continue;
        }
        link.textContent = value;
        link.href = id === 'aboutEmail' ? 'mailto:' + value : value;
        button.hidden = false;
        button.onclick = async () => {
            const copied = await copyPlanText(value, dialog);
            status.textContent = t(copied ? 'copied' : 'copyFailed');
        };
    }
    document.getElementById('aboutBtn').onclick = () => {
        status.textContent = '';
        dialog.showModal();
    };
    dialog.querySelector('.settings-close').onclick = () => dialog.close();
    dialog.onclick = event => {
        if (event.target !== dialog) return;
        const rect = dialog.getBoundingClientRect();
        if (event.clientX < rect.left || event.clientX > rect.right ||
            event.clientY < rect.top || event.clientY > rect.bottom) dialog.close();
    };
})();
