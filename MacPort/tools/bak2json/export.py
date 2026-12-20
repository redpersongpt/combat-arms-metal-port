"""Write the master data of a decoded backup as JSON / SQL files (deterministic output).

Layout (all paths relative to the output data directory, MacPort/cae-lobby/data):

  master/<Table>.json[.gz]      COMBATARMS tables of class master/state (rows included)
  master/log/<Table>.json[.gz]  COMBATARMS_LOG tables of class master/state
  master/schema.json            schema of every table of both databases (all classes)
  master/manifest.json          sources (SHA-256), per-table class/row count/file/SHA-256, procs
  procs/<name>.sql              COMBATARMS procedures/views/functions (UTF-8, original line ends)
  procs/log/<name>.sql          COMBATARMS_LOG modules

Table classes:
  master  static game data (catalog, rewards, events ...): rows exported
  state   global server runtime state (counters, locks): rows exported as the initial state
  user    per-player rows of the BR test accounts (ids, nicknames, passwords, IP/MAC/HWID ...):
          rows withheld, schema only (row count still verified)
  log     log tables: rows withheld, schema only
"""

import gzip
import hashlib
import io
import json
import os
import re

import mssqlbak

FORMAT = 1
GZIP_THRESHOLD = None         # bytes; table JSON larger than this is written as .json.gz (None: never)

# columns that identify a player, a clan or a machine: a table with one of them holds user data
USER_COLUMNS = {'oiduser', 'oidusergroup', 'oiduser_group', 'rival_oiduser', 'blockoiduser', 'strnexonid',
                'nickname', 'sendnickname', 'sendoiduser', 'recevieroiduser', 'leadoid', 'followoid',
                'sendoid', 'recvoid', 'userid', 'macaddress', 'hwid', 'ipaddress', 'ip', 'clanuid',
                'clanid', 'oiduserclan'}
USER_TABLE_PREFIXES = ('cbt_user', 'cbt__user')
USER_TABLES = {'TMP_MacData'}                      # MAC address dump without a user column
# global state; checked before the name/column rules. CBT_UserAdvertise (BeginNo, ReadNo; one row)
# is the server-wide read cursor of cbp_ad_request/cbp_ad_message_register despite its CBT_User name.
STATE_TABLES = {'CBT_GachaTurn', 'CBT_HiSecTodayCount', 'CBT_NXGradeCurrentNo', 'CBT_SeasonalRanking',
                'CBT___AccessEntryLock', 'CBT_ServerCurrentMode', 'CBT_NxProductOrderNo',
                'CBT_UserAdvertise', '__RefactorLog'}
LOG_DB_MASTER = {'CBT_AchieveBase', 'CBT_AchieveCondition', 'CBT_AchieveReward', 'CBT_AchieveUnlock',
                 'CBT_BlockCommandList', 'CBT_LocalInfo_LOGDB', 'CBT_SA_MigrationInfo', 'CBT_LobbyServerName'}
LOG_NAME = re.compile(r'(log\d*|log_\d+)$', re.I)

CLASS_DOC = {
    'master': 'static game data; rows exported',
    'state': 'global server runtime state (counters, locks); rows exported as the initial state',
    'user': 'per-player data of the BR test accounts; rows withheld (privacy), schema only',
    'log': 'log tables; rows withheld, schema only',
}
EXPORTED = ('master', 'state')
MODULE_TYPES = {'P': 'procedure', 'V': 'view', 'FN': 'scalar function', 'IF': 'inline table function',
                'TF': 'table function', 'TR': 'trigger'}


def classify(dbkey, table):
    name = table.name
    cols = {c.name.lower() for c in table.columns}
    if dbkey == 'COMBATARMS_LOG':
        return 'master' if name in LOG_DB_MASTER else 'log'
    if name in STATE_TABLES:
        return 'state'
    if LOG_NAME.search(name):
        return 'log'
    if name in USER_TABLES or name.lower().startswith(USER_TABLE_PREFIXES) or cols & USER_COLUMNS:
        return 'user'
    return 'master'


# ---------------------------------------------------------------------------------- values

def jval(v):
    if v is None:
        return 'null'
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, mssqlbak.Float32):
        if v.text is None:
            raise ValueError('non-finite real value')
        return v.text
    if isinstance(v, int):
        return str(v)
    if isinstance(v, float):
        if v != v or v in (float('inf'), float('-inf')):
            raise ValueError('non-finite float value')
        return repr(v)
    if isinstance(v, mssqlbak.Decimal):
        return v.text
    if isinstance(v, str):
        return json.dumps(v, ensure_ascii=False)
    if isinstance(v, (bytes, bytearray)):
        return json.dumps('0x' + bytes(v).hex().upper())
    raise TypeError('cannot encode %r' % (v,))


def column_info(db, col):
    info = {'name': col.name, 'type': col.sql_type(), 'nullable': col.nullable}
    if col.identity:
        info['identity'] = True
    if col.computed:
        info['computed'] = True
    if col.default_object:
        info['default'] = db.definition(col.default_object)
    return info


def primary_key(table):
    for ix in table.indexes:
        if ix['primary_key']:
            return ix['keys']
    return None


def row_order(table):
    if table.base_index == 1:
        ix = [i for i in table.indexes if i['index_id'] == 1]
        if ix:
            return 'clustered index %s (%s)' % (ix[0]['name'], ', '.join(ix[0]['keys']))
        return 'clustered index'
    return 'heap (allocation order)'


def table_json(db, dbkey, table, cls, rows):
    """Deterministic JSON text: header fields, one column per line, one row per line."""
    out = io.StringIO()
    w = out.write
    w('{"table":%s,"database":%s,"class":%s,"row_count":%d,\n'
      % (json.dumps(table.name), json.dumps(dbkey), json.dumps(cls), len(rows)))
    w('"primary_key":%s,\n' % json.dumps(primary_key(table)))
    w('"order":%s,\n' % json.dumps(row_order(table)))
    w('"columns":[\n')
    cols = [json.dumps(column_info(db, c), ensure_ascii=False, separators=(',', ':')) for c in table.columns]
    w(',\n'.join(cols))
    w('\n],\n"rows":[')
    if rows:
        w('\n')
        w(',\n'.join('[' + ','.join(jval(v) for v in r) + ']' for r in rows))
        w('\n')
    w(']}\n')
    return out.getvalue()


def table_schema(db, table, cls):
    return {
        'class': cls,
        'rows': table.rcrows,
        'created': table.created,
        'modified': table.modified,
        'primary_key': primary_key(table),
        'order': row_order(table),
        'columns': [column_info(db, c) for c in table.columns],
        'indexes': table.indexes,
        'checks': [{'name': n, 'definition': d} for n, d in db.check_constraints(table.oid)],
    }


def gzip_bytes(data):
    bio = io.BytesIO()
    with gzip.GzipFile(filename='', mode='wb', fileobj=bio, compresslevel=9, mtime=0) as gz:
        gz.write(data)
    return bio.getvalue()


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def lsn_text(lsn):
    return None if lsn is None else '%d:%d:%d' % lsn


class Writer(object):
    """Collects files in memory; `commit` writes them and removes the files that the previous
    run generated (listed in the old manifest) but this run does not. Other files in the
    output directories (e.g. master/hidden_pairs.json of another package) are never touched."""

    def __init__(self, outdir):
        self.outdir = outdir
        self.files = {}

    def add(self, rel, data):
        if rel.lower() in {k.lower() for k in self.files}:
            raise ValueError('output path %s collides with another one (case-insensitive)' % rel)
        self.files[rel] = data

    def commit(self, previous):
        for rel, data in sorted(self.files.items()):
            path = os.path.join(self.outdir, rel)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'wb') as f:
                f.write(data)
        removed = []
        for rel in sorted(previous):
            if rel not in self.files and os.path.isfile(os.path.join(self.outdir, rel)):
                os.remove(os.path.join(self.outdir, rel))
                removed.append(rel)
        return removed


def manifest_files(manifest):
    """All output files a manifest lists (relative paths)."""
    out = set()
    for tables in manifest.get('tables', {}).values():
        out.update(e['file'] for e in tables.values() if e.get('file'))
    for procs in manifest.get('procs', {}).values():
        out.update(e['file'] for e in procs.values())
    if manifest.get('schema'):
        out.add(manifest['schema']['file'])
    return out


def source_info(db, path):
    m = db.mtf
    st = db.store.stats
    return {
        'file': os.path.basename(path),
        'size': os.path.getsize(path),
        'sha256': sha256_file(path),
        'database': db.db_name,
        'backup_set': m.set_name,
        'media_write_date': m.media_write_date,
        'sql_server_dbi_version': db.dbi_version,
        'dbi_create_version': db.dbi_create_version,
        'max_page_lsn': lsn_text(db.store.max_lsn()),
        'pages': {k: st[k] for k in sorted(st)},
    }


def build(dbs, log=print):
    """dbs: [(dbkey, path, Database)] with dbkey COMBATARMS / COMBATARMS_LOG.
    Returns (files {relative path: bytes}, manifest dict). Nothing is written."""
    w = Writer(None)
    manifest = {
        'format': FORMAT,
        'generator': 'MacPort/tools/bak2json/bak2json.py',
        'paths_relative_to': 'MacPort/cae-lobby/data',
        'classes': CLASS_DOC,
        'sources': {},
        'tables': {},
        'procs': {},
    }
    schema = {}
    for dbkey, path, db in dbs:
        sub = '' if dbkey == 'COMBATARMS' else 'log/'
        manifest['sources'][dbkey] = source_info(db, path)
        tables = {}
        schema[dbkey] = {}
        for name in sorted(db.tables, key=lambda n: (n.lower(), n)):
            t = db.tables[name]
            cls = classify(dbkey, t)
            rows = db.table_rows(name)
            if len(rows) != t.rcrows:
                raise mssqlbak.BakError('%s.%s: decoded %d rows, sysrowsets.rcrows says %d'
                                        % (dbkey, name, len(rows), t.rcrows))
            schema[dbkey][name] = table_schema(db, t, cls)
            entry = {'class': cls, 'rows': len(rows)}
            if cls in EXPORTED:
                data = table_json(db, dbkey, t, cls, rows).encode('utf-8')
                rel = 'master/%s%s.json' % (sub, name)
                if GZIP_THRESHOLD is not None and len(data) > GZIP_THRESHOLD:
                    entry['json_sha256'] = sha256(data)
                    data = gzip_bytes(data)
                    rel += '.gz'
                w.add(rel, data)
                entry['file'] = rel
                entry['size'] = len(data)
                entry['sha256'] = sha256(data)
            tables[name] = entry
        manifest['tables'][dbkey] = tables
        procs = {}
        for name, typ, created, modified, raw in db.modules():
            if typ not in MODULE_TYPES:
                continue        # defaults and check constraints are in schema.json
            text, enc = db.decode_definition(raw)
            if not re.search(r'\bcreate\b', text, re.I):
                raise mssqlbak.BakError('%s: definition without CREATE (encrypted module?)' % name)
            rel = 'procs/%s%s.sql' % (sub, name.replace(';', '__'))
            data = text.encode('utf-8')
            w.add(rel, data)
            procs[name] = {'type': typ, 'file': rel, 'sha256': sha256(data), 'stored_as': enc,
                           'lines': len(text.splitlines()), 'created': created, 'modified': modified}
        manifest['procs'][dbkey] = procs
        nexp = sum(1 for e in tables.values() if e['class'] in EXPORTED)
        log('%s: %d tables (%d with rows exported), %d rows decoded, %d modules'
            % (dbkey, len(tables), nexp, sum(e['rows'] for e in tables.values()), len(procs)))
    sdata = (json.dumps(schema, ensure_ascii=False, indent=1, sort_keys=True) + '\n').encode('utf-8')
    w.add('master/schema.json', sdata)
    manifest['schema'] = {'file': 'master/schema.json', 'sha256': sha256(sdata)}
    mdata = (json.dumps(manifest, ensure_ascii=False, indent=1, sort_keys=True) + '\n').encode('utf-8')
    w.add('master/manifest.json', mdata)
    return w.files, manifest


def write(files, outdir, log=print):
    """Write the files of `build`; remove files that the previous manifest listed but the new
    output does not have."""
    w = Writer(outdir)
    w.files = dict(files)
    previous = set()
    old = os.path.join(outdir, 'master/manifest.json')
    if os.path.isfile(old):
        with open(old, 'rb') as f:
            previous = manifest_files(json.loads(f.read().decode('utf-8')))
    for r in w.commit(previous):
        log('removed stale %s' % r)


def compare(files, outdir):
    """Differences between `build` output and the files on disk: [(path, problem)]."""
    out = []
    for rel, data in sorted(files.items()):
        path = os.path.join(outdir, rel)
        if not os.path.isfile(path):
            out.append((rel, 'missing'))
            continue
        with open(path, 'rb') as f:
            if f.read() != data:
                out.append((rel, 'differs'))
    old = os.path.join(outdir, 'master/manifest.json')
    if os.path.isfile(old):
        with open(old, 'rb') as f:
            for rel in sorted(manifest_files(json.loads(f.read().decode('utf-8'))) - set(files)):
                out.append((rel, 'stale (not generated any more)'))
    return out
