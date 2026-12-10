"""Optional v1.4.1 method audit. No replacement of historical screens.
Only full observed paired blocks, no claim of independence from seed labels.
Exact order-statistic interval is conditional on iid continuous block effects;
coverage at least nominal under ties (median with balanced sign probabilities).
Conservative additional guard: original screen can only be retained/downgraded.
"""
import math
import numpy as np

def exact_interval(values, alpha=.05):
    x=np.sort(np.asarray(values,dtype=float)); n=len(x)
    if n<1 or not np.isfinite(x).all() or not 0<alpha<1: raise ValueError('invalid sample')
    chosen=None
    for k in range(1,(n+1)//2+1):
        coverage=1-2*sum(math.comb(n,j) for j in range(k))/2**n
        if coverage>=1-alpha: chosen=([float(x[k-1]),float(x[n-k])],coverage,k)
    return chosen

def noise(x):
    q1,q3=np.quantile(x,[.25,.75]);return float(max(abs(q1),abs(q3),q3-q1,abs(np.median(x))))

def check(blocks, original, independence, relevance=.02):
    if independence not in ('DISTINCT_PROCESS_INPUT_CONDITIONAL','SAME_PROCESS','UNKNOWN'): raise ValueError('provenance')
    if not 0<relevance<1: raise ValueError('relevance')
    if not blocks or any(len(b)==0 for b in blocks): raise ValueError('empty blocks')
    a=np.asarray(blocks,float)
    if a.ndim!=3 or a.shape[2]!=3 or not np.isfinite(a).all() or np.any(a<=0): raise ValueError('invalid paired values')
    logs=np.log(a); e=logs[:,:,0]-logs[:,:,1]; e2=logs[:,:,2]-logs[:,:,1]; c=logs[:,:,0]-logs[:,:,2]
    bm=np.median(e,axis=1); bm2=np.median(e2,axis=1); cb=np.median(c,axis=1)
    pooled=noise(c.ravel()); bn=noise(cb); threshold=max(bn,pooled)*3
    ci=exact_interval(bm) if independence=='DISTINCT_PROCESS_INPUT_CONDITIONAL' else None
    ci2=exact_interval(bm2) if independence=='DISTINCT_PROCESS_INPUT_CONDITIONAL' else None
    reason=[]; pos=original in ('POSITIVE_BLOCK_SCREEN','POSITIVE_SCREEN'); neg=original in ('NEGATIVE_BLOCK_SCREEN','NEGATIVE_SCREEN')
    if pos or neg:
        if abs(float(np.median(c)))>math.log(1.03):reason.append('POOLED_CONTROL_BIAS')
        if independence!='DISTINCT_PROCESS_INPUT_CONDITIONAL': reason.append('NO_INDEPENDENT_BLOCK_EVIDENCE')
        elif ci is None or ci2 is None: reason.append('INSUFFICIENT_BLOCKS_FOR_FINITE_EXACT_95_INTERVAL')
        elif pos and min(ci[0][0],ci2[0][0])<=max(-math.log1p(-relevance),threshold): reason.append('EXACT_OR_CONTROL_MARGIN_NOT_MET')
        elif neg and max(ci[0][1],ci2[0][1])>=-max(math.log1p(relevance),threshold): reason.append('EXACT_OR_CONTROL_MARGIN_NOT_MET')
    return dict(original=original,screen='INCONCLUSIVE_ADDITIONAL_GUARD' if reason else original,reasons=reason,pooled_control_noise_log=pooled,block_control_noise_log=bn,exact_ci=ci,exact_a2_ci=ci2,independence=independence,conditional_only=True,not_confirmatory=True)
