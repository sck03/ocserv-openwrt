"""Exercise browser request lifetimes with a real page and an isolated preview."""
import argparse
import json
from pathlib import Path
from urllib.parse import parse_qs

ROOT = Path(__file__).resolve().parents[1]
from playwright.sync_api import sync_playwright, expect
from server_browser_support import online_payload, summary_payload, refresh_page

parser = argparse.ArgumentParser()
parser.add_argument('--url', default='http://127.0.0.1:22981/')
parser.add_argument('--browser-channel', default='chrome')
args = parser.parse_args()
checks = []
with sync_playwright() as pw:
    browser = pw.chromium.launch(channel=args.browser_channel, headless=True)
    page = browser.new_page()
    errors = []
    page.on('pageerror', lambda error: errors.append(str(error)))
    page.clock.install()
    page.goto(args.url, wait_until='networkidle')
    expect(page.get_by_role('tab')).to_have_count(5)
    for tab, field, value in (('服务设置', '服务端口（TCP）', '5555'),
                              ('客户端配置', '客户端实际连接的服务器地址', 'unsaved.example.com:10443')):
        current = page.get_by_role('tab', name=tab, exact=True)
        current.click()
        page.get_by_label(field, exact=True).fill(value)
        page.evaluate('window.editedForm = document.querySelector("#easy-panel form")')
        current.click()
        current.press('Enter')
        page.clock.run_for(12000)
        expect(page.get_by_label(field, exact=True)).to_have_value(value)
        assert page.evaluate('editedForm === document.querySelector("#easy-panel form")')
    checks.append('reselecting the current tab by pointer or keyboard retains unsaved settings and profile fields')
    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()
    expect(page.get_by_role('button', name='开启', exact=True)).to_be_disabled()
    expect(page.get_by_text('请先保存或放弃未保存的更改，再开启此功能。')).to_be_visible()
    checks.append('drafts on other tabs prevent starting a confirmation window')
    page.get_by_role('tab', name='服务设置', exact=True).click()
    expect(page.get_by_label('服务端口（TCP）', exact=True)).to_have_value('5555')
    page.get_by_role('tab', name='客户端配置', exact=True).click()
    expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_have_value('unsaved.example.com:10443')
    page.get_by_role('button', name='刷新', exact=True).click()
    page.get_by_role('dialog').get_by_role('button', name='取消', exact=True).click()
    expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_have_value('unsaved.example.com:10443')
    page.get_by_role('button', name='刷新', exact=True).click()
    page.get_by_role('dialog').get_by_role('button', name='放弃并刷新', exact=True).click()
    expect(page.get_by_role('dialog')).to_have_count(0)
    expect(page.locator('.easy-edit-state')).to_be_hidden()
    checks.append('cross-tab drafts survive navigation and cancelled refresh; explicit discard clears both')
    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()
    expect(page.get_by_role('button', name='开启', exact=True)).to_be_enabled()

    # A save owns the controls until its follow-up snapshot has finished.
    page.get_by_role('tab', name='账号与在线用户', exact=True).click()
    page.get_by_role('button', name='＋ 添加账号', exact=True).click()
    dialog = page.get_by_role('dialog')
    dialog.get_by_label('登录账号', exact=True).fill('operation-fixture')
    dialog.get_by_label('密码', exact=True).fill('FixturePassword123')
    dialog.get_by_label('再次输入密码', exact=True).fill('FixturePassword123')
    pending_actions, pending_data = [], []
    page.route('**/easy/action', lambda route: pending_actions.append(route))
    def capture_saved_snapshot(route):
        pending_data.append(route)
        page.evaluate('window.savedSnapshotWaiting = true')
    page.route('**/easy/data', capture_saved_snapshot)
    dialog.get_by_role('button', name='保存账号', exact=True).click()
    expect(dialog.get_by_label('登录账号', exact=True)).to_be_disabled()
    expect(dialog.get_by_label('密码', exact=True)).to_be_disabled()
    expect(page.get_by_role('button', name='刷新', exact=True)).to_be_disabled()
    assert len(pending_actions) == 1
    checks.append('a pending save locks editable fields as well as buttons')
    with page.expect_request('**/easy/data'):
        pending_actions[0].fulfill(response=pending_actions[0].fetch())
    page.wait_for_function('window.savedSnapshotWaiting === true')
    assert len(pending_data) == 1
    expect(dialog.get_by_role('button', name='保存账号', exact=True)).to_be_disabled()
    expect(dialog.get_by_role('button', name='取消', exact=True)).to_be_disabled()
    page.clock.run_for(12000)
    assert len(pending_actions) == len(pending_data) == 1
    checks.append('a successful save keeps controls locked while refreshing its result')
    pending_data[0].abort()
    expect(page.get_by_role('dialog')).to_have_count(0)
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_contain_text('操作已成功，但状态刷新失败')
    expect(page.get_by_role('button', name='刷新', exact=True)).to_be_enabled()
    assert len(pending_actions) == 1
    saved = page.request.get(args.url + 'easy/data').json()['data']['users']
    assert sum(user['name'] == 'operation-fixture' for user in saved) == 1
    checks.append('a failed post-save refresh closes the saved form and reports success without retrying')
    page.unroute('**/easy/action')
    page.unroute('**/easy/data')

    # Rejected saves retain the form, values and original disabled constraints.
    page.get_by_role('tab', name='客户端配置', exact=True).click()
    page.get_by_label('客户端实际连接的服务器地址', exact=True).fill('retry.example.com:10443')
    page.route('**/easy/action', lambda route: route.fulfill(status=409, json={'ok': False, 'error': 'stale_revision'}))
    page.get_by_role('button', name='保存客户端设置', exact=True).click()
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_contain_text('配置已被其他页面修改')
    expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_have_value('retry.example.com:10443')
    expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_be_enabled()
    page.unroute('**/easy/action')
    checks.append('a rejected save restores editable controls and preserves entered values')
    refresh_page(page)
    expect(page.get_by_role('dialog')).to_have_count(0)

    # Each read-only dialog owns and cancels its request, including on replacement.
    page.evaluate("""() => {
        const original = window.fetch;
        window.readerSignals = [];
        window.fetch = (url, options) => {
            if (url.endsWith('/guard-log') || url.endsWith('/proxy-status')) {
                window.readerSignals.push(options.signal);
                return new Promise((resolve, reject) => {
                    options.signal.addEventListener('abort', () => reject(new Error('aborted')), {once: true});
                });
            }
            return original(url, options);
        };
    }""")
    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()
    page.get_by_role('button', name='查看日志', exact=True).click()
    page.get_by_role('dialog').get_by_role('button', name='刷新日志', exact=True).click()
    assert page.evaluate('window.readerSignals.length') == 1
    page.get_by_role('dialog').get_by_role('button', name='关闭', exact=True).click()
    assert page.evaluate('window.readerSignals[0].aborted'), 'closed log dialog retained its fetch'
    checks.append('closing a log dialog aborts its single pending read')
    page.get_by_role('button', name='检查代理', exact=True).click()
    page.get_by_role('dialog').get_by_role('button', name='重新检查', exact=True).click()
    assert page.evaluate('window.readerSignals.length') == 2
    page.get_by_role('dialog').get_by_role('button', name='取消', exact=True).click()
    assert page.evaluate('window.readerSignals[1].aborted'), 'closed diagnostics retained its fetch'
    checks.append('closing diagnostics aborts its single pending read')
    for index in range(50):
        label = '查看日志' if index % 2 == 0 else '检查代理'
        page.get_by_role('button', name=label, exact=True).click()
        assert page.evaluate('window.readerSignals.filter(signal => !signal.aborted).length') == 1
        page.get_by_role('dialog').press('Escape')
    assert page.evaluate('window.readerSignals.every(signal => signal.aborted)')
    checks.append('50 alternating log and diagnostic dialogs leave no live read requests')
    page.get_by_role('button', name='查看日志', exact=True).click()
    page.evaluate("() => [...document.querySelectorAll('button')].find(b => b.textContent === '刷新').click()")
    expect(page.get_by_role('dialog')).to_have_count(0)
    assert page.evaluate('window.readerSignals.every(signal => signal.aborted)')
    checks.append('replacing the whole page also cancels the removed dialog read')

    page.evaluate("window.summaryNode = document.querySelector('.easy-summary').firstChild")
    for _ in range(3):
        with page.expect_response('**/easy/status'):
            page.clock.run_for(3000)
    assert page.evaluate("window.summaryNode === document.querySelector('.easy-summary').firstChild"), 'unchanged status rebuilt the summary'
    checks.append('unchanged router status preserves existing summary controls')

    # Only changed regions should be redrawn; polling must also update actions.
    page.get_by_role('tab', name='账号与在线用户', exact=True).click()
    status = page.request.get(args.url + 'easy/status').json()
    status['data']['online'] = [{'id': '7', 'name': 'poll-fixture', 'ip': '192.0.2.1',
                                'vpn_ip': '10.77.0.7', 'since': 'now', 'state': 'connected'}]
    page.route('**/easy/status', lambda route: route.fulfill(json=summary_payload(status)))
    page.route('**/easy/online', lambda route: route.fulfill(json=online_payload(status)))
    page.clock.run_for(5000)
    expect(page.get_by_role('cell', name='192.0.2.1', exact=True)).to_be_visible()
    page.evaluate("window.summaryNode = document.querySelector('.easy-summary').firstChild")
    status['data']['online'][0]['ip'] = '192.0.2.2'
    page.clock.run_for(5000)
    expect(page.get_by_role('cell', name='192.0.2.2', exact=True)).to_be_visible()
    assert page.evaluate("window.summaryNode === document.querySelector('.easy-summary').firstChild"), 'online details rebuilt unchanged summary'
    checks.append('online detail changes update the list without rebuilding summary cards')

    page.evaluate("window.onlineNode = document.querySelector('#easy-online table')")
    status['data']['running'] = False
    page.clock.run_for(5000)
    expect(page.get_by_role('button', name='启动服务', exact=True)).to_be_visible()
    assert page.evaluate("window.onlineNode === document.querySelector('#easy-online table')"), 'service state rebuilt unchanged online list'
    page.get_by_role('button', name='启动服务', exact=True).click()
    expect(page.get_by_role('dialog')).to_contain_text('使用已保存的配置启动服务')
    page.get_by_role('button', name='取消', exact=True).click()
    checks.append('service state changes update the action and preserve unchanged online controls')
    page.unroute('**/easy/status')
    page.unroute('**/easy/online')
    page.clock.run_for(20000)
    expect(page.get_by_role('button', name='停止服务', exact=True)).to_be_visible()

    # Even a failed mutation invalidates a poll started before it.
    obsolete = []
    page.route('**/easy/status', lambda route: obsolete.append(route))
    page.clock.run_for(5000)
    page.wait_for_function('true')
    assert len(obsolete) == 1
    page.route('**/easy/action', lambda route: route.fulfill(status=409, json={'ok': False, 'error': 'stale_revision'}))
    page.get_by_role('button', name='关闭开机启动', exact=True).click()
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_contain_text('配置已被其他页面修改')
    obsolete[0].fulfill(json=summary_payload(status))
    page.wait_for_timeout(100)
    expect(page.get_by_role('button', name='停止服务', exact=True)).to_be_visible()
    expect(page.locator('.easy-summary').first).to_contain_text('运行中')
    checks.append('a delayed pre-mutation poll is discarded even when the mutation fails')
    page.unroute('**/easy/status')
    page.unroute('**/easy/action')

    # Hiding a tab while its poll is in flight must not redraw or confirm state.
    obsolete.clear()
    page.route('**/easy/status', lambda route: obsolete.append(route))
    page.clock.run_for(5000)
    page.wait_for_function('true')
    assert len(obsolete) == 1
    page.evaluate("Object.defineProperty(document, 'hidden', {configurable:true, value:true})")
    obsolete[0].fulfill(json=summary_payload(status))
    page.wait_for_timeout(100)
    expect(page.locator('.easy-summary').first).to_contain_text('运行中')
    checks.append('an in-flight poll does not update a tab hidden before its response')
    page.evaluate("Object.defineProperty(document, 'hidden', {configurable:true, value:false})")
    page.unroute('**/easy/status')
    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()

    # A full refresh started before editing must not discard the new input.
    refreshes = []
    def delayed_refresh(route):
        refreshes.append((route, route.fetch()))
    page.route('**/easy/data', delayed_refresh)
    refresh_page(page)
    page.wait_for_function('true')
    page.get_by_role('tab', name='服务设置', exact=True).click()
    page.get_by_label('每个账号最多在线设备数', exact=True).fill('3')
    refreshes[0][0].fulfill(response=refreshes[0][1])
    page.wait_for_timeout(100)
    expect(page.get_by_label('每个账号最多在线设备数', exact=True)).to_have_value('3')
    page.unroute('**/easy/data', delayed_refresh)
    checks.append('a delayed full refresh preserves input entered after the request started')

    page.route('**/easy/data', delayed_refresh)
    refresh_page(page)
    page.wait_for_function('true')
    page.get_by_role('tab', name='账号与在线用户', exact=True).click()
    page.get_by_role('button', name='＋ 添加账号', exact=True).click()
    refreshes[1][0].fulfill(response=refreshes[1][1])
    page.wait_for_timeout(100)
    expect(page.get_by_role('dialog')).to_be_visible()
    page.get_by_role('button', name='取消', exact=True).click()
    page.unroute('**/easy/data', delayed_refresh)
    checks.append('a delayed full refresh preserves a dialog opened after the request started')
    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()

    # A network request that never returns must be aborted, then polled again.
    requests = []
    def stalled(route):
        requests.append(route)
        if len(requests) > 1:
            route.continue_()
    page.route('**/easy/status', stalled)
    page.clock.run_for(3000)
    page.wait_for_function('true')
    assert len(requests) == 1
    page.clock.run_for(12000)
    assert len(requests) == 1, 'overlapping status requests'
    page.clock.run_for(6000)
    page.wait_for_function('true')
    assert len(requests) >= 2, 'timed-out request blocked future polling'
    expect(page.get_by_role('button', name='开启', exact=True)).to_be_enabled()
    checks.append('stalled status aborts within 15 seconds, resumes, and retains disabled-mode eligibility')
    requests[0].abort()
    page.unroute('**/easy/status', stalled)

    # Repeated refresh clicks share the same pending full-data request.
    loads = []
    page.route('**/easy/data', lambda route: loads.append(route))
    page.evaluate("""() => {
        const button = [...document.querySelectorAll('button')].find(b => b.textContent === '刷新');
        for (let i = 0; i < 50; ++i) button.click();
    }""")
    page.wait_for_function('true')
    assert len(loads) == 1, 'refresh spawned duplicate requests'
    with page.expect_response('**/easy/guard-status'):
        loads[0].continue_()
    expect(page.get_by_role('button', name='开启', exact=True)).to_be_enabled()
    page.unroute('**/easy/data')
    checks.append('50 refresh clicks issue one full-data request')

    # A pre-mutation refresh must never replace the snapshot fetched after save.
    older = []
    prior = page.request.get(args.url + 'easy/data').json()
    def old_refresh(route):
        if not older:
            older.append(route)
        else:
            route.continue_()
    page.route('**/easy/data', old_refresh)
    refresh_page(page)
    page.get_by_role('tab', name='账号与在线用户', exact=True).click()
    page.get_by_role('button', name='＋ 添加账号', exact=True).click()
    dialog = page.get_by_role('dialog')
    dialog.get_by_label('登录账号', exact=True).fill('refresh-race')
    dialog.get_by_label('密码', exact=True).fill('FixturePassword123')
    dialog.get_by_label('再次输入密码', exact=True).fill('FixturePassword123')
    with page.expect_response('**/easy/action'):
        dialog.get_by_role('button', name='保存账号', exact=True).click()
    older[0].fulfill(json=prior)
    expect(page.get_by_role('dialog')).to_have_count(0)
    expect(page.get_by_role('cell', name='refresh-race', exact=True)).to_have_count(1)
    page.unroute('**/easy/data', old_refresh)
    checks.append('a delayed refresh cannot overwrite a successful mutation with old data')
    older.clear()
    page.route('**/easy/data', old_refresh)
    refresh_page(page)
    page.get_by_role('button', name='＋ 添加账号', exact=True).click()
    dialog = page.get_by_role('dialog')
    dialog.get_by_label('登录账号', exact=True).fill('refresh-error-race')
    dialog.get_by_label('密码', exact=True).fill('FixturePassword123')
    dialog.get_by_label('再次输入密码', exact=True).fill('FixturePassword123')
    dialog.get_by_role('button', name='保存账号', exact=True).click()
    expect(page.get_by_role('dialog')).to_have_count(0)
    expect(page.get_by_role('cell', name='refresh-error-race', exact=True)).to_have_count(1)
    older[0].abort()
    page.wait_for_timeout(100)
    expect(page.get_by_text('账号已生效，其他在线用户保持连接。', exact=True)).to_be_visible()
    page.unroute('**/easy/data', old_refresh)
    checks.append('a failed obsolete refresh cannot replace a successful mutation notice')
    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()

    # A timeout while reading the response body must also clear the request.
    page.evaluate("""() => {
        const original = window.fetch;
        window.bodyAttempts = 0;
        window.fetch = (url, options) => {
            if (url.endsWith('/status') && ++window.bodyAttempts === 1) {
                const response = new Response();
                response.json = () => new Promise((resolve, reject) => {
                    options.signal.addEventListener('abort', () => reject(new Error('aborted')), {once: true});
                });
                return Promise.resolve(response);
            }
            return original(url, options);
        };
    }""")
    page.clock.run_for(3000)
    page.wait_for_function('window.bodyAttempts === 1')
    page.clock.run_for(21000)
    page.wait_for_function('window.bodyAttempts >= 2')
    checks.append('stalled JSON response body also times out and releases polling')

    # Hidden tabs must not create new router queries.
    page.evaluate("Object.defineProperty(document, 'hidden', {configurable:true, value:true})")
    before = page.evaluate('window.bodyAttempts')
    page.clock.run_for(60000)
    assert page.evaluate('window.bodyAttempts') == before
    checks.append('hidden tab stops periodic router queries')

    # An uncertain mutation must release controls without silently repeating it.
    page.evaluate("Object.defineProperty(document, 'hidden', {configurable:true, value:false})")
    actions = []
    page.route('**/easy/action', lambda route: actions.append(route))
    page.evaluate("""() => [...document.querySelectorAll('button')].find(b => b.textContent.includes('开机')).click()""")
    page.wait_for_function('true')
    assert len(actions) == 1
    page.clock.run_for(123000)
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_contain_text('服务端可能仍在执行')
    page.clock.run_for(60000)
    assert len(actions) == 1, 'timed-out mutation was retried'
    actions[0].abort()
    page.unroute('**/easy/action')
    checks.append('mutation timeout reports uncertain outcome and never automatically retries')

    # A reload reads the retained receipt instead of replaying an uncertain write.
    resumed_reads, replayed_writes = [], []
    page.on('request', lambda req: resumed_reads.append(req) if '/easy/operation?' in req.url else None)
    page.route('**/easy/action', lambda route: replayed_writes.append(route))
    page.reload(wait_until='networkidle')
    page.clock.run_for(1600)
    expect(page.get_by_role('tab', name='服务设置', exact=True)).to_be_enabled()
    assert len(resumed_reads) == 1 and not replayed_writes
    assert page.evaluate("sessionStorage.getItem('ocserv-easy-operation:/easy')") is None
    page.unroute('**/easy/action')
    checks.append('reload checks an uncertain receipt once, releases an unknown receipt and never replays the write')

    # Background guard transitions must not erase a form edited before the poll.
    full = page.request.get(args.url + 'easy/data').json()
    original_revision = full['data']['revision']
    status = page.request.get(args.url + 'easy/status').json()
    page.route('**/easy/status', lambda route: route.fulfill(json=status))
    background_loads, confirmations = [], []
    def background_data(route):
        background_loads.append(route)
        route.fulfill(json=full)
    page.route('**/easy/data', background_data)
    def plan_or_confirm(route):
        payload = json.loads(parse_qs(route.request.post_data)['payload'][0])
        if payload['action'] == 'settings_plan':
            assert payload['revision'] == original_revision
            route.fulfill(json={'ok': True, 'data': {'effect': 'settings_plan',
                'impact': {'vpn_restart': True}, 'impact_token': 'planned-impact'}})
        else:
            confirmations.append(route)
    page.route('**/easy/action', plan_or_confirm)
    page.get_by_role('tab', name='服务设置', exact=True).click()
    page.get_by_label('每个账号最多在线设备数', exact=True).fill('3')
    for phase in ('restoring', 'disabled'):
        status['data']['guard'] = {'phase': phase, 'enabled': phase != 'disabled'}
        with page.expect_response('**/easy/status'):
            page.clock.run_for(12000 if phase == 'restoring' else 3000)
        page.wait_for_timeout(100)
    expect(page.get_by_label('每个账号最多在线设备数', exact=True)).to_have_value('3')
    assert not background_loads, 'guard recovery refreshed an unsaved form'
    checks.append('guard recovery preserves existing unsaved settings without extra full-data requests')

    status['data']['guard'] = {'phase': 'pending', 'enabled': True, 'token': 'pending-fixture', 'allowed_actions': ['disable', 'confirm']}
    full['data']['guard'] = status['data']['guard'].copy()
    full['data']['revision'] = 'new-guard-revision'
    with page.expect_response('**/easy/status'):
        page.clock.run_for(12000)
    page.wait_for_timeout(100)
    expect(page.get_by_label('每个账号最多在线设备数', exact=True)).to_have_value('3')
    assert not background_loads and not confirmations, 'automatic confirmation replaced the form revision'
    checks.append('automatic guard confirmation waits while an unsaved form owns its original revision')
    expect(page.get_by_role('button', name='保存并应用', exact=True)).to_be_disabled()
    guard_notice = page.get_by_text('请先关闭 VPN-only 开关', exact=False)
    expect(guard_notice).to_be_visible()
    status['data']['guard'] = {'phase': 'disabled', 'enabled': False}
    with page.expect_response('**/easy/status'):
        page.clock.run_for(3000)
    expect(page.get_by_role('button', name='保存并应用', exact=True)).to_be_enabled()
    expect(guard_notice).to_be_hidden()

    page.get_by_role('button', name='保存并应用', exact=True).click()
    with page.expect_request('**/easy/action') as submitted:
        page.get_by_role('dialog').get_by_role('button', name='确认', exact=True).click()
    payload = json.loads(parse_qs(submitted.value.post_data)['payload'][0])
    assert payload['revision'] == original_revision and payload['settings']['max_same'] == '3'
    confirmations[0].fulfill(status=409, json={'ok': False, 'error': 'stale_revision'})
    expect(page.get_by_role('dialog')).to_contain_text('配置已被其他页面修改')
    page.get_by_role('dialog').get_by_role('button', name='取消', exact=True).click()
    expect(page.get_by_label('每个账号最多在线设备数', exact=True)).to_have_value('3')
    checks.append('saving the retained form uses its original revision and preserves input on a conflict')

    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()
    full = page.request.get(args.url + 'easy/data').json()
    status = page.request.get(args.url + 'easy/status').json()
    page.clock.run_for(3000)
    assert not background_loads, 'leaving the edited tab discarded its draft'
    page.get_by_role('tab', name='服务设置', exact=True).click()
    expect(page.get_by_label('每个账号最多在线设备数', exact=True)).to_have_value('3')
    page.get_by_role('tab', name='VPN 专用上网', exact=True).click()
    with page.expect_response('**/easy/data'):
        refresh_page(page)
    expect(page.get_by_role('button', name='开启', exact=True)).to_be_enabled()
    assert len(background_loads) == 1
    page.clock.run_for(9000)
    assert len(background_loads) == 1, 'completed deferred refresh was repeated'
    checks.append('cross-tab drafts defer recovery refresh until explicit discard; discard refreshes exactly once')
    page.unroute('**/easy/status')
    page.unroute('**/easy/data')
    page.unroute('**/easy/action')
    # Superseded reads release their fetch immediately, without waiting for the
    # timeout. Use abort-aware promises so no router or real clock is involved.
    def stall_reads(paths):
        page.evaluate("""paths => {
            const original = window.fetch;
            window.stalledReads = [];
            window.fetch = (url, options) => {
                if (!paths.some(path => url.endsWith('/' + path))) return original(url, options);
                window.stalledReads.push({url, signal: options.signal});
                return new Promise((resolve, reject) => {
                    options.signal.addEventListener('abort', () => reject(new Error('aborted')), {once: true});
                });
            };
        }""", paths)

    page.reload(wait_until='networkidle')
    stall_reads(['data', 'status'])
    page.clock.run_for(5000)
    page.wait_for_function('window.stalledReads.length === 1')
    refresh_page(page)
    assert page.evaluate('window.stalledReads[0].signal.aborted'), 'full refresh retained the obsolete status query'
    page.route('**/easy/action', lambda route: route.fulfill(status=409, json={'ok': False, 'error': 'stale_revision'}))
    page.get_by_role('button', name='关闭开机启动', exact=True).click()
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_contain_text('配置已被其他页面修改')
    assert page.evaluate('window.stalledReads.every(read => read.signal.aborted)'), 'mutation retained an obsolete read'
    checks.append('full refresh cancels polling and a mutation cancels the superseded full refresh')
    page.unroute('**/easy/action')

    page.reload(wait_until='networkidle')
    stall_reads(['data'])
    page.get_by_role('tab', name='服务设置', exact=True).click()
    for index in range(50):
        refresh_page(page)
        page.get_by_label('每个账号最多在线设备数', exact=True).fill(str(index % 3 + 1))
        assert page.evaluate('window.stalledReads.every(read => read.signal.aborted)'), 'editing retained an obsolete refresh'
    assert page.evaluate('window.stalledReads.length') == 50, 'canceled refresh blocked its replacement'
    expect(page.get_by_label('每个账号最多在线设备数', exact=True)).to_have_value('2')
    checks.append('50 refresh/edit cycles retain the input and leave no obsolete fetches')
    refresh_page(page)
    page.get_by_role('tab', name='账号与在线用户', exact=True).click()
    page.get_by_role('button', name='＋ 添加账号', exact=True).click()
    assert page.evaluate('window.stalledReads.every(read => read.signal.aborted)'), 'opening a form retained the old refresh'
    checks.append('opening an editing dialog cancels the obsolete full refresh')

    # Cancellation can race a response already buffered by fetch. The old
    # completion must neither publish nor release the newer request's slot.
    page.reload(wait_until='networkidle')
    full = page.request.get(args.url + 'easy/data').json()
    page.evaluate("""() => {
        const original = window.fetch;
        window.delayedReads = [];
        window.fetch = (url, options) => url.endsWith('/data')
            ? new Promise((resolve, reject) => window.delayedReads.push({resolve, reject}))
            : original(url, options);
    }""")
    page.get_by_role('tab', name='服务设置', exact=True).click()
    refresh_page(page)
    page.get_by_label('每个账号最多在线设备数', exact=True).fill('3')
    refresh_page(page)
    page.evaluate("window.delayedReads[0].reject(new Error('obsolete failure'))")
    refresh_page(page)
    assert page.evaluate('window.delayedReads.length') == 2, 'old completion released its replacement'
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_have_count(0)
    page.evaluate('data => window.delayedReads[1].resolve(Response.json(data))', full)
    expect(page.get_by_label('每个账号最多在线设备数', exact=True)).to_have_value(full['data']['settings']['max_same'])
    checks.append('a late canceled failure cannot publish an error or release the newer read slot')

    page.reload(wait_until='networkidle')
    stall_reads(['status'])
    page.clock.run_for(5000)
    page.wait_for_function('window.stalledReads.length === 1')
    page.evaluate("""() => {
        Object.defineProperty(document, 'hidden', {configurable:true, value:true});
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    assert page.evaluate('window.stalledReads[0].signal.aborted'), 'hidden page retained a status fetch'
    page.clock.run_for(60000)
    assert page.evaluate('window.stalledReads.length') == 1
    page.evaluate("""() => {
        Object.defineProperty(document, 'hidden', {configurable:true, value:false});
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    page.clock.run_for(3000)
    page.wait_for_function('window.stalledReads.length === 2')
    checks.append('hiding a page aborts polling immediately and showing it resumes one query')
    for path, tab, ready in [('client-status', '客户端配置', '保存客户端设置'), ('guard-status', 'VPN 专用上网', '开启')]:
        page.reload(wait_until='networkidle')
        interrupted = []
        def hold_first(route):
            interrupted.append(route)
            if len(interrupted) > 1:
                route.continue_()
        page.route('**/easy/' + path, hold_first)
        page.route('**/easy/action', lambda route: route.fulfill(status=400, json={'ok': False, 'error': 'busy'}))
        with page.expect_request('**/easy/' + path):
            page.get_by_role('tab', name=tab, exact=True).click()
        page.get_by_role('button', name='关闭开机启动', exact=True).click()
        expect(page.get_by_role('button', name=ready, exact=True)).to_be_visible()
        assert len(interrupted) == 2
        interrupted[0].abort()
        page.unroute('**/easy/action')
        page.unroute('**/easy/' + path)
    checks.append('a rejected write resumes exactly the interrupted capability query on the visible tab')
    page.reload(wait_until='networkidle')
    optional = []
    page.route('**/easy/client-status', lambda route: optional.append(route))
    page.get_by_role('tab', name='客户端配置', exact=True).click()
    expect(page.get_by_text('正在检查功能可用性…', exact=True)).to_be_visible()
    page.get_by_role('tab', name='服务设置', exact=True).click()
    expect(page.get_by_label('服务端口（TCP）', exact=True)).to_be_visible()
    optional[0].fulfill(response=optional[0].fetch())
    expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_have_count(0)
    checks.append('slow optional trust cannot block settings or overwrite a later tab')
    page.get_by_role('tab', name='客户端配置', exact=True).click()
    page.wait_for_function('document.querySelector("#easy-panel").textContent.includes("正在检查")')
    optional[-1].fulfill(status=400, json={'ok':False, 'error':'ca_unavailable'})
    expect(page.get_by_role('button', name='重试', exact=True)).to_be_visible()
    page.unroute('**/easy/client-status')
    page.get_by_role('button', name='重试', exact=True).click()
    expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_be_visible()
    checks.append('failed optional capability requests have an explicit working retry')
    page.get_by_role('tab', name='服务设置', exact=True).click()
    refresh_page(page)
    expect(page.get_by_label('服务端口（TCP）', exact=True)).to_be_visible()
    revision = page.request.get(args.url + 'easy/data').json()['data']['revision']
    changed = page.request.post(args.url + 'easy/action', form={
        'token': 'local-preview-only', 'payload': json.dumps({
            'api_version': 10, 'revision': revision, 'action': 'save_user',
            'name': 'capability-fixture', 'password': 'FixturePassword123', 'group': '*', 'enabled': True})})
    assert changed.ok and changed.json()['ok'], changed.text()
    page.get_by_role('tab', name='客户端配置', exact=True).click()
    expect(page.locator('#easy-panel .easy-notice.error')).to_contain_text('配置已被其他页面修改')
    expect(page.get_by_role('button', name='下载 .vpn 连接配置', exact=True)).to_have_count(0)
    checks.append('capability results from another configuration revision cannot enable exports')
    page.get_by_role('button', name='重新加载配置', exact=True).click()
    expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_be_visible()
    expect(page.get_by_role('button', name='重新加载配置', exact=True)).to_have_count(0)
    checks.append('stale capability recovery reloads the base revision before retrying capabilities')

    # The action executes, but its response is lost. In-page refresh must only
    # query the original receipt and release controls after its result refresh.
    writes, receipts = [], []
    def lost_receipt(route):
        writes.append(route.request.post_data)
        result = route.fetch()
        assert result.ok and result.json()['ok'], result.text()
        route.fulfill(status=503, json={'ok': False, 'error': 'network_error'})
    page.route('**/easy/action', lost_receipt)
    before = page.request.get(args.url + 'easy/data').json()['data']['autostart']
    page.get_by_role('button', name='关闭开机启动' if before else '开机自动启动', exact=True).click()
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_be_visible()
    pending = page.evaluate('sessionStorage.getItem("ocserv-easy-operation:/easy")')
    assert pending and len(writes) == 1
    def capture_receipt(route):
        receipts.append(route)
        page.evaluate('window.receiptWaiting = true')
    page.route('**/easy/operation?*', capture_receipt)
    refresh_page(page)
    expect(page.locator('#ocserv-easy')).to_have_attribute('aria-busy', 'true')
    with page.expect_request('**/easy/operation?*'):
        page.clock.run_for(1500)
    page.wait_for_function('window.receiptWaiting === true')
    assert len(receipts) == 1 and receipts[0].request.url.endswith('id=' + pending)
    expect(page.get_by_role('button', name='刷新', exact=True)).to_be_disabled()
    receipts[0].fulfill(response=receipts[0].fetch())
    expect(page.locator('#ocserv-easy')).to_have_attribute('aria-busy', 'false')
    assert page.evaluate('sessionStorage.getItem("ocserv-easy-operation:/easy")') is None
    assert len(writes) == 1
    assert json.loads(parse_qs(writes[0])['payload'][0])['command'] == ('disable' if before else 'enable')
    current = page.request.get(args.url + 'easy/data').json()['data']['autostart']
    expect(page.get_by_role('button', name='关闭开机启动' if current else '开机自动启动', exact=True)).to_be_enabled()
    page.unroute('**/easy/action')
    page.unroute('**/easy/operation?*')
    checks.append('in-page refresh resumes a lost receipt without replaying its mutation')
    page.reload(wait_until='networkidle')
    page.get_by_role('tab', name='服务设置', exact=True).click()
    port = page.get_by_label('服务端口（TCP）', exact=True)
    port.fill('4444')
    page.evaluate('''() => {
        const original = window.fetch;
        window.settingsWrites = [];
        window.fetch = async (url, options) => {
            const payload = options && options.body && new URLSearchParams(options.body).get('payload');
            const action = payload && JSON.parse(payload);
            if (action && action.action === 'settings') window.settingsWrites.push(action);
            const result = await original(url, options);
            if (action && action.action === 'settings_plan') {
                await new Promise(resolve => { window.releasePlan = resolve; });
            }
            return result;
        };
        window.restoreFetch = () => { window.fetch = original; };
    }''')
    port.press('Enter')
    page.wait_for_function('typeof window.releasePlan === "function"')
    port.fill('4445')
    page.evaluate('window.releasePlan()')
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_contain_text('预览期间设置已修改')
    expect(page.get_by_role('dialog')).to_have_count(0)
    assert page.evaluate('window.settingsWrites.length') == 0
    expect(port).to_have_value('4445')
    page.evaluate('window.restoreFetch()')
    port.press('Enter')
    expect(page.get_by_role('dialog')).to_have_count(1)
    page.get_by_role('dialog').get_by_role('button', name='确认', exact=True).click()
    expect(page.get_by_role('dialog')).to_have_count(0)
    expect(page.get_by_label('服务端口（TCP）', exact=True)).to_have_value('4445')
    checks.append('editing during settings preview invalidates the old plan and a fresh preview saves the latest draft')
    expect(page.locator('#ocserv-easy')).to_have_attribute('aria-busy', 'false')
    page.evaluate('''() => {
        const original = window.fetch;
        window.previewEvents = [];
        window.fetch = async (url, options) => {
            const payload = options && options.body && new URLSearchParams(options.body).get('payload');
            const action = payload && JSON.parse(payload);
            window.previewEvents.push({url,action:action && action.action});
            if (action && action.action === 'service') {
                await new Promise(resolve => { window.releaseService = resolve; });
                return new Response(JSON.stringify({ok:false,error:'stale_revision'}), {
                    status:409,headers:{'Content-Type':'application/json'}});
            }
            const result = await original(url, options);
            if (action && action.action === 'settings_plan') {
                window.previewSignal = options.signal;
                await new Promise(resolve => { window.releasePlan = resolve; });
            }
            return result;
        };
        window.restoreFetch = () => { window.fetch = original; };
        window.releasePlan = null;
    }''')
    page.get_by_role('button', name='保存并应用', exact=True).click()
    try:
        page.wait_for_function('typeof window.releasePlan === "function"', timeout=5000)
    except Exception:
        print(page.evaluate('''() => ({events:window.previewEvents, busy:document.querySelector('#ocserv-easy').getAttribute('aria-busy'),
            notice:document.querySelector('#ocserv-easy > .easy-notice').textContent,
            invalid:[...document.querySelectorAll('input:invalid,select:invalid,textarea:invalid')].map(n=>({value:n.value,error:n.validationMessage,label:[...document.querySelectorAll('label')].find(l=>l.htmlFor===n.id)?.textContent})),
            buttons:[...document.querySelectorAll('#easy-panel button')].map(n=>({text:n.textContent,disabled:n.disabled}))})'''), flush=True)
        raise
    page.get_by_role('button', name='停止服务', exact=True).click()
    assert page.evaluate('window.previewSignal.aborted')
    page.get_by_role('dialog').get_by_role('button', name='确认', exact=True).click()
    page.wait_for_function('typeof window.releaseService === "function"')
    page.evaluate('window.releasePlan()')
    expect(page.get_by_role('dialog')).to_have_count(1)
    expect(page.get_by_role('dialog')).to_contain_text('停止 VPN')
    expect(page.get_by_role('button', name='保存并应用', exact=True)).to_be_disabled()
    page.evaluate('window.releaseService()')
    expect(page.get_by_role('dialog')).to_contain_text('配置已被其他页面修改')
    page.get_by_role('dialog').get_by_role('button', name='取消', exact=True).click()
    expect(page.get_by_role('button', name='保存并应用', exact=True)).to_be_enabled()
    expect(page.get_by_label('服务端口（TCP）', exact=True)).to_have_value('4445')
    page.evaluate('window.restoreFetch()')
    checks.append('a competing mutation cancels settings preview; late replies cannot stack dialogs or unlock controls')
    page.get_by_role('tab', name='客户端配置', exact=True).click()
    expect(page.get_by_role('button', name='下载 .vpn 连接配置', exact=True)).to_be_enabled()
    page.evaluate('''() => {
        const original = window.fetch;
        window.fetch = (url, options) => {
            if (!url.endsWith('/download')) return original(url, options);
            window.downloadSignal = options.signal;
            return new Promise((resolve, reject) => {
                window.releaseDownload = () => resolve(new Response('fixture', {
                    headers:{'Content-Type':'application/octet-stream'}}));
                options.signal.addEventListener('abort', () => reject(new Error('aborted')));
            });
        };
        window.restoreFetch = () => { window.fetch = original; };
    }''')
    page.get_by_role('button', name='下载 .vpn 连接配置', exact=True).click()
    page.clock.run_for(20000)
    assert not page.evaluate('window.downloadSignal.aborted')
    with page.expect_download():
        page.evaluate('window.releaseDownload()')
    expect(page.get_by_role('button', name='下载 .vpn 连接配置', exact=True)).to_be_enabled()
    page.get_by_role('button', name='下载 .vpn 连接配置', exact=True).click()
    page.clock.run_for(30000)
    expect(page.locator('#ocserv-easy > .easy-notice.error')).to_contain_text('超时')
    expect(page.get_by_role('button', name='下载 .vpn 连接配置', exact=True)).to_be_enabled()
    page.get_by_role('button', name='下载 .vpn 连接配置', exact=True).click()
    page.get_by_role('tab', name='账号与在线用户', exact=True).click()
    assert page.evaluate('window.downloadSignal.aborted')
    page.evaluate('window.restoreFetch()')
    checks.append('exports survive 20-second validation, time out at 30 seconds and cancel when leaving the page')
    page.goto(args.url, wait_until='networkidle')
    def tab(name):
        page.get_by_role('tab', name=name, exact=True).click()

    def save_address(host):
        tab('客户端配置')
        page.get_by_label('客户端实际连接的服务器地址', exact=True).fill(host)
        page.get_by_role('button', name='保存客户端设置', exact=True).click()
        expect(page.get_by_label('客户端实际连接的服务器地址', exact=True)).to_have_value('https://' + host)
        tab('服务设置')

    tab('服务设置')
    dpd = page.get_by_label('断线检测间隔（秒）', exact=True)
    dpd.fill('90')
    save_address('merged.example.com:10443')
    expect(dpd).to_have_value('90')
    address = page.get_by_label('员工连接地址', exact=True)
    expect(address).to_have_value('https://merged.example.com:10443')
    mode = page.get_by_label('流量路由方式', exact=True)
    mode.select_option('split')
    page.get_by_label('VPN 路由', exact=True).fill('\n'.join(f'10.60.{n}.0/24' for n in range(129)))
    mode.select_option('all')
    save = page.get_by_role('button', name='保存并应用', exact=True)
    with page.expect_request('**/easy/action') as planned:
        save.click()
    values = json.loads(parse_qs(planned.value.post_data)['payload'][0])['settings']
    assert values['routes'] == [] and values['dpd'] == '90'
    with page.expect_response('**/easy/data'):
        page.get_by_role('dialog').get_by_role('button', name='确认', exact=True).click()
    expect(dpd).to_have_value('90')
    checks.append('cross-tab save merges disjoint edits and full mode drops hidden split routes before preview and apply')
    address.locator('xpath=ancestor::details').locator('summary').click()
    address.fill('local.example.com:10443')
    save_address('saved.example.com:10443')
    expect(save).to_be_disabled()
    page.get_by_role('button', name='使用已保存的值', exact=True).click()
    expect(address).to_have_value('https://saved.example.com:10443')
    expect(save).to_be_enabled()
    checks.append('an edit to a shared field needs explicit conflict resolution')

    tab('VPN 专用上网')
    enable = page.get_by_role('button', name='开启', exact=True)
    expect(enable).to_be_enabled()
    summary = page.request.get(args.url + 'easy/status').json()
    guard = page.request.get(args.url + 'easy/guard-status').json()
    page.route('**/easy/status', lambda route: route.fulfill(json=summary))
    page.route('**/easy/guard-status', lambda route: route.fulfill(json=guard))
    for running in (False, True):
        summary['data']['running'] = running
        guard['data'].update(available=running, allowed_actions=['enable'] if running else [])
        with page.expect_response('**/easy/guard-status'):
            page.clock.run_for(3000)
        expect(enable).to_be_enabled(enabled=running)
    checks.append('disabled Guard eligibility refreshes in both directions when service status changes')
    assert not errors, errors
    browser.close()
report = {'passed': len(checks), 'checks': checks, 'browser_errors': errors}
output = ROOT / 'test-results/server-polling.json'
output.parent.mkdir(exist_ok=True)
output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
print(json.dumps(report, ensure_ascii=False))
