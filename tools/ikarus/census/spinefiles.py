# The file lists (Polish) of all Spine projects that have Polish, into files/<id>.json
import json, os, sys, time
# the data (lists, DATs, audits, the table) lie in build-ikarus/census of the repository, which git ignores
here = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'build-ikarus', 'census')
os.makedirs(here, exist_ok=True)
os.makedirs(os.path.join(here, 'files'), exist_ok=True)
projects = json.load(open(os.path.join(here, 'projects.json'), encoding='utf-8'))['Projects']

import subprocess
def post(endpoint, body):
    out = subprocess.run(['curl', '-s', '-m', '60', '-A', 'OpenGothic', '-H', 'Content-Type: application/json', '--data-binary', '@-',
                          'https://clockwork-origins.com:19181/' + endpoint], input=json.dumps(body).encode(), capture_output=True, check=True).stdout
    return json.loads(out)

pl = [p for p in projects if int(p.get('SupportedLanguages', '0')) & 4]
print('projects', len(projects), 'with Polish', len(pl))
for p in pl:
    out = os.path.join(here, 'files', p['ProjectID'] + '.json')
    if os.path.exists(out):
        continue
    for attempt in range(3):
        try:
            r = post('requestProjectFiles', {'Username': '', 'Password': '', 'Language': 'Polish', 'ProjectID': int(p['ProjectID'])})
            json.dump(r, open(out, 'w', encoding='utf-8'))
            break
        except Exception as e:
            print('ERR', p['ProjectID'], e)
            time.sleep(2)
print('done')
