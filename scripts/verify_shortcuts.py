"""Check the distributed workflow sources, setup fields and signed file hashes."""
import hashlib
import json
import plistlib
from pathlib import Path

root = Path(__file__).resolve().parents[1]
manifest = json.loads((root / 'shortcuts/manifest.json').read_text(encoding='utf-8'))
assert len(manifest) == 2
for entry in manifest:
    source = (root / entry['source']).read_bytes()
    signed = (root / entry['signed_file']).read_bytes()
    assert hashlib.sha256(source).hexdigest() == entry['source_sha256']
    assert hashlib.sha256(signed).hexdigest() == entry['signed_sha256']
    assert signed.startswith(b'AEA1') and entry['signing_mode'] == 'anyone'
    workflow = plistlib.loads(source)
    actions = workflow['WFWorkflowActions']
    questions = workflow['WFWorkflowImportQuestions']
    for question in questions:
        assert question['Category'] == 'Parameter'
        assert 0 <= question['ActionIndex'] < len(actions)
        assert question['ParameterKey'] in ('WFTextActionText', 'WFLocation')
    host_question = next(q for q in questions if q['ParameterKey'] == 'WFTextActionText')
    host = actions[host_question['ActionIndex']]
    assert host['WFWorkflowActionIdentifier'] == 'is.workflow.actions.gettext'
    assert host['WFWorkflowActionParameters']['WFTextActionText']['Value']['string'] == 'http://afu-a1.local'
    identifiers = [a['WFWorkflowActionIdentifier'] for a in actions]
    log = identifiers.index('is.workflow.actions.health.quantity.log')
    requests = [i for i, value in enumerate(identifiers) if value == 'is.workflow.actions.downloadurl']
    assert len(requests) == 2 and requests[0] < log < requests[1]
    assert any(a['WFWorkflowActionParameters'].get('WFConditionalActionString', {}).get('Value', {}).get('string') == 'record'
               for a in actions if a['WFWorkflowActionIdentifier'] == 'is.workflow.actions.conditional')
    if 'Location' in entry['source']:
        assert len(questions) == 2
        question = next(q for q in questions if q['ParameterKey'] == 'WFLocation')
        location = actions[question['ActionIndex']]
        assert location['WFWorkflowActionIdentifier'] == 'is.workflow.actions.location'
        assert 'WFLocation' not in location['WFWorkflowActionParameters']
        distance_index = identifiers.index('is.workflow.actions.getdistance')
        assert distance_index < requests[0]
        distance = actions[distance_index]['WFWorkflowActionParameters']
        assert distance['WFGetDirectionsActionMode'] == 'Direct'
        assert distance['WFDistanceUnit'] == 'Kilometers'
        condition = next(a['WFWorkflowActionParameters'] for a in actions
                         if a['WFWorkflowActionIdentifier'] == 'is.workflow.actions.conditional')
        assert condition['WFNumberValue'] == '0.2' and condition['WFCondition'] == 1
    else:
        assert len(questions) == 1
    print(entry['signed_file'] + ': source, setup questions and signed hash verified')
print('Phone import, actual location and locked execution still require device testing.')
