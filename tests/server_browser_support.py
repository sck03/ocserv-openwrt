"""Build coherent summary/list replies for browser fault injection."""
import hashlib
import json


def refresh_page(page):
    """Explicitly discard fixture edits before requesting a fresh server snapshot."""
    page.get_by_role('button', name='刷新', exact=True).click()
    discard = page.get_by_role('dialog').get_by_role('button', name='放弃并刷新', exact=True)
    if discard.is_visible():
        discard.click()


def online_payload(payload):
    data = dict(payload['data'])
    rows = data.get('online', []) if data.get('running') else []
    raw = json.dumps([rows, bool(data.get('online_error'))], sort_keys=True).encode()
    data.update(online=rows, online_count=len(rows),
                online_version=hashlib.sha256(raw).hexdigest()[:32] if data.get('running') else 'stopped')
    return dict(payload, data=data)


def summary_payload(payload):
    result = online_payload(payload)
    result['data'] = {key: value for key, value in result['data'].items()
                      if key in ('running', 'online_count', 'online_version', 'online_error', 'guard',
                                 'installation_pending', 'maintenance_pending', 'recovery_pending')}
    return result
